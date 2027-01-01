#include "Panels/ShaderEditorPanel.hpp"
#include "EditorContext.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Core/Application.hpp"
#include <imgui.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace Mixture
{
	namespace
	{
		constexpr size_t Limit = 256 * 1024;

		auto ResolveShader(UUID id) -> std::filesystem::path
		{
			const auto meta = AssetRegistry::Get().GetMetadata(id);
			auto root = IAssetFileResolver::DefaultRoot();
			auto path = IAssetFileResolver::Create(root)->Resolve(AssetType::Shader, meta.FilePath);
			AssetMetadata disk;
			if (!id.IsValid() || meta.Type != AssetType::Shader || !path || path->extension() != ".slang" || std::filesystem::is_symlink(root / "Shader") ||
				!AssetSerializer::TryLoadMetadata(*path, disk) || disk.ID != id || disk.Type != AssetType::Shader)
				throw std::runtime_error("Choose a registered Slang source");
			return *path;
		}

		auto ReadText(const std::filesystem::path& path) -> std::string
		{
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			const auto size = file.tellg();
			if (size < 0 || size > static_cast<std::streamoff>(Limit))
				throw std::runtime_error("Cannot read shader or source exceeds 256 KiB");
			std::string source(static_cast<size_t>(size), '\0');
			if (!file.seekg(0).read(source.data(), static_cast<std::streamsize>(size)) || source.contains('\0'))
				throw std::runtime_error("Invalid source text");
			return source;
		}
	} // namespace

	void ShaderEditorPanel::Open(UUID id)
	{
		auto source = ReadText(ResolveShader(id));
		m_Buffer.assign(Limit + 1, 0);
		std::ranges::copy(source, m_Buffer.begin());
		m_Saved = std::move(source);
		m_ID = id;
		Queue();
	}

	void ShaderEditorPanel::Queue()
	{
		m_Jump = false;
		m_Message.clear();
		m_Model.QueuePreview(m_ID, m_Buffer.data(), ++m_Revision);
	}

	void ShaderEditorPanel::Save()
	{
		if (!m_Model.Valid())
			return;
		const auto path = ResolveShader(m_ID);
		if (ReadText(path) != m_Saved)
			throw std::runtime_error("Source changed on disk. Reopen before saving.");
		std::string next = m_Buffer.data();
		if (next == m_Saved)
			return;
		auto temp = path;
		temp += "." + std::to_string(static_cast<uint64_t>(UUID())) + ".tmp";
		std::ofstream file(temp, std::ios::binary | std::ios::noreplace);
		if (!file)
			throw std::runtime_error("Cannot stage source");
		file.write(next.data(), static_cast<std::streamsize>(next.size()));
		file.close();
		std::error_code error;
		if (file)
			std::filesystem::rename(temp, path, error);
		if (!file || error)
		{
			std::filesystem::remove(temp, error);
			throw std::runtime_error("Cannot replace shader");
		}
		// The normal file watcher owns reload and device-thread activation.
		m_Saved = std::move(next);
		m_Message = "Saved. Check the console for pipeline activation.";
	}

	void ShaderEditorPanel::OnUpdate(float)
	{
		using namespace std::chrono_literals;
		try
		{
			if (m_Job.valid())
			{
				if (m_Job.wait_for(0ms) != std::future_status::ready)
					return;
				if (m_Model.ApplyPreview(m_Running, m_Job.get()) && !m_Model.Diagnostics().empty())
				{
					const auto path = AssetRegistry::Get().GetPath(m_ID).string();
					if (m_Model.Valid())
						OPAL_WARN("ShaderEditor", "{} {}", path, m_Model.Diagnostics());
					else
						OPAL_ERROR("ShaderEditor", "{} {}", path, m_Model.Diagnostics());
				}
			}
			if (auto job = m_Model.Take())
			{
				m_Running = job->Revision;
				auto api = Application::Get().GetContext().GetAPI();
				m_Job = std::async(std::launch::async, [source = std::move(job->Source), api]
								   { return ShaderCompiler::CompileDetailed(source, api); });
			}
		}
		catch (const std::exception& e)
		{
			m_Message = e.what();
		}
	}

	void ShaderEditorPanel::OnDetach()
	{
		if (m_Job.valid())
			m_Job.wait();
	}

	void ShaderEditorPanel::OnDrawImGui()
	{
		if (!ImGui::Begin(m_Name.c_str(), &m_IsOpen))
		{
			ImGui::End();
			return;
		}
		try
		{
			const bool dirty = !m_Buffer.empty() && m_Saved != m_Buffer.data();
			ImGui::BeginDisabled(dirty);
			const bool open = ImGui::Button("Open Default.slang or drop shader");
			UUID requested = 0;
			if (ImGui::BeginDragDropTarget())
			{
				if (const auto* payload = ImGui::AcceptDragDropPayload("MIXTURE_ASSET"); payload && payload->DataSize == sizeof(AssetDrag))
				{
					AssetDrag value{};
					std::memcpy(&value, payload->Data, sizeof(value));
					if (value.Type == AssetType::Shader)
						requested = value.ID;
				}
				ImGui::EndDragDropTarget();
			}
			ImGui::EndDisabled();
			if (!dirty && open)
				Open(AssetRegistry::Get().FindByPath(AssetType::Shader, "Default.slang").ID);
			if (!dirty && requested.IsValid())
				Open(requested);
			if (!m_Buffer.empty())
			{
				ImGui::TextUnformatted(AssetRegistry::Get().GetPath(m_ID).string().c_str());
				ImGui::BeginDisabled(!dirty || !m_Model.Valid());
				bool save = ImGui::Button("Save");
				ImGui::EndDisabled();
				if (save)
					Save();
				ImGui::SameLine();
				if (ImGui::Button("Discard and reload"))
					Open(m_ID);
				if (m_Model.Line() && ImGui::Button("Jump to diagnostic"))
					m_Jump = true;
				if (!m_Model.Diagnostics().empty())
					ImGui::TextWrapped("%s", m_Model.Diagnostics().c_str());
				if (m_Model.Reflection())
					for (const auto& member : m_Model.Reflection()->SurfaceMembers)
						ImGui::Text("%s @ %zu", member.Name.c_str(), member.Offset);
				if (m_Jump)
					ImGui::SetKeyboardFocusHere();
				if (ImGui::InputTextMultiline("##source", m_Buffer.data(), m_Buffer.size(), ImVec2(-1, 300), ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackAlways, [](ImGuiInputTextCallbackData* data)
											  {
auto& self=*static_cast<ShaderEditorPanel*>(data->UserData);
if(self.m_Jump){
int start=0;
for(size_t line=1;line<self.m_Model.Line()&&start<data->BufTextLen;++line)
while(start<data->BufTextLen&&data->Buf[start++]!='\n'){}
data->CursorPos=data->SelectionStart=start;
while(start<data->BufTextLen&&data->Buf[start]!='\n')++start;
data->SelectionEnd=start;self.m_Jump=false;
}
return 0; }, this))
					Queue();
			}
		}
		catch (const std::exception& e)
		{
			m_Message = e.what();
		}
		if (!m_Message.empty())
			ImGui::TextWrapped("%s", m_Message.c_str());
		ImGui::End();
	}
} // namespace Mixture
