#include "Panels/ScriptEditorPanel.hpp"
#include "EditorContext.hpp"
#include "ScriptEditing.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"
#include "Mixture/Scripting/ScriptRuntime.hpp"
#include <imgui.h>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace Mixture
{
	namespace
	{
		auto ResolveScript(UUID id) -> std::filesystem::path
		{
			auto root = IAssetFileResolver::DefaultRoot();
			auto path = IAssetFileResolver::Create(root)->Resolve(AssetType::Script, AssetRegistry::Get().GetPath(id));
			AssetMetadata disk;
			if (!id.IsValid() || !path || path->extension() != ".cs" || std::filesystem::is_symlink(root / "Script") ||
				!AssetSerializer::TryLoadMetadata(*path, disk) || disk.ID != id || disk.Type != AssetType::Script)
				throw std::runtime_error("Drop a registered C# script");
			return *path;
		}

		auto ReadSource(const std::filesystem::path& path) -> std::string
		{
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			const auto size = file.tellg();
			if (size < 0 || size > static_cast<std::streamoff>(ScriptLimit))
				throw std::runtime_error("Source unavailable or exceeds 64 KiB");
			std::string text(static_cast<size_t>(size), '\0');
			if (!file.seekg(0).read(text.data(), static_cast<std::streamsize>(size)) || text.contains('\0'))
				throw std::runtime_error("Invalid script text");
			return text;
		}
	} // namespace

	void ScriptEditorPanel::Open(UUID id)
	{
		auto text = ReadSource(ResolveScript(id));
		m_Buffer.assign(ScriptLimit + 1, 0);
		std::ranges::copy(text, m_Buffer.begin());
		m_Superseded = true;
		m_ID = id;
		m_Saved = std::move(text);
		m_Message.clear();
	}

	void ScriptEditorPanel::Save()
	{
		const auto path = ResolveScript(m_ID);
		std::string source = m_Buffer.data();
		if (source == m_Saved)
			return;
		if (ReadSource(path) != m_Saved)
			throw std::runtime_error("Source changed on disk. Reload before saving.");
		auto temp = path;
		temp += "." + std::to_string(static_cast<uint64_t>(UUID())) + ".tmp";
		std::ofstream file(temp, std::ios::binary | std::ios::noreplace);
		if (!file)
			throw std::runtime_error("Cannot stage script");
		file.write(source.data(), static_cast<std::streamsize>(source.size()));
		file.close();
		std::error_code error;
		if (file)
			std::filesystem::rename(temp, path, error);
		if (!file || error)
		{
			std::filesystem::remove(temp, error);
			throw std::runtime_error("Cannot replace script");
		}
		m_Saved = std::move(source);
		m_Message = "Saved. Check the console for reload errors.";
	}

	void ScriptEditorPanel::OnDetach()
	{
		if (m_Check.valid())
		{
			m_Check.wait();
			m_Check = {};
		}
	}

	void ScriptEditorPanel::OnUpdate(float)
	{
		if (!m_Check.valid() || m_Check.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
			return;
		try
		{
			auto result = m_Check.get();
			if (m_Superseded)
				return;
			if (!result)
			{
				m_Message = result.error();
				OPAL_ERROR("Script", "{}", m_Message);
				return;
			}
			m_Message = "C# compilation succeeded";
			if (m_SaveAfterCheck)
				Save();
		}
		catch (const std::exception& e)
		{
			m_Message = e.what();
			OPAL_ERROR("Script", "{}", m_Message);
		}
	}

	void ScriptEditorPanel::OnDrawImGui()
	{
		if (!ImGui::Begin(m_Name.c_str(), &m_IsOpen))
		{
			ImGui::End();
			return;
		}
		try
		{
			ImGui::TextWrapped("Inspect and check syntax without executing. Scripts run with your user permissions. Enable trusted scripts under File for one play session.");
			const bool dirty = !m_Buffer.empty() && m_Saved != m_Buffer.data();
			ImGui::Button("Drop C# script");
			UUID requested = 0;
			if (ImGui::BeginDragDropTarget())
			{
				if (const auto* payload = ImGui::AcceptDragDropPayload("MIXTURE_ASSET"); payload && payload->DataSize == sizeof(AssetDrag))
				{
					AssetDrag value{};
					std::memcpy(&value, payload->Data, sizeof(value));
					if (value.Type == AssetType::Script)
						requested = value.ID;
				}
				ImGui::EndDragDropTarget();
			}
			if (requested.IsValid())
			{
				if (dirty)
					m_Message = "Save or discard changes first.";
				else
					Open(requested);
			}
			if (!m_Buffer.empty())
			{
				ImGui::TextUnformatted(AssetRegistry::Get().GetPath(m_ID).string().c_str());
				if (ImGui::InputTextMultiline("##script", m_Buffer.data(), m_Buffer.size(), ImVec2(-1, 300), ImGuiInputTextFlags_AllowTabInput))
				{
					m_Superseded = true;
					m_Message.clear();
				}
				if (!m_Buffer.front() && ImGui::Button("Insert C# player template"))
				{
					std::ranges::copy(PlayerTemplate, m_Buffer.begin());
					m_Buffer[PlayerTemplate.size()] = 0;
					m_Superseded = true;
					m_Message.clear();
				}
				ImGui::BeginDisabled(m_Check.valid());
				bool check = ImGui::Button("Compile without running");
				ImGui::SameLine();
				bool save = ImGui::Button("Save");
				ImGui::EndDisabled();
				ImGui::SameLine();
				if (ImGui::Button("Discard and reload"))
					Open(m_ID);
				if (check || save)
				{
					m_Check = std::async(std::launch::async, [source = std::string(m_Buffer.data())]
										 { return ScriptRuntime::Validate(source); });
					m_SaveAfterCheck = save;
					m_Superseded = false;
					m_Message = "Compiling C#...";
				}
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
