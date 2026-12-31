#include "Panels/ContentBrowserPanel.hpp"

#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Scene/Components.hpp"
#include <chrono>
#include <imgui.h>

namespace Mixture
{
	ContentBrowserPanel::ContentBrowserPanel(std::filesystem::path assetsPath, Ref<EditorContext> context)
		: IEditorPanel("Content Browser", true), m_Context(std::move(context)), m_BaseDirectory(std::move(assetsPath))
	{
		if (!std::filesystem::exists(m_BaseDirectory))
		{
			std::filesystem::create_directories(m_BaseDirectory);
		}
	}

	void ContentBrowserPanel::OnDetach()
	{
		if (m_Scan.valid())
		{
			m_Scan.wait();
			m_Scan = {};
		}
		m_Model = {};
		m_Rows.clear();
		m_UntilScan = 0;
		if (m_Import.valid())
		{
			m_Import.wait();
			m_Import = {};
		}
	}

	void ContentBrowserPanel::Refresh(float dt)
	{
		using namespace std::chrono_literals;
		m_UntilScan -= dt;
		if (m_Scan.valid())
		{
			if (m_Scan.wait_for(0s) != std::future_status::ready)
				return;
			auto changes = m_Scan.get();
			m_ScanError = changes.Error;
			for (const auto& path : changes.Removed)
				m_Rows.erase(path);
			for (auto& row : changes.Updated)
			{
				const auto key = row.Path;
				m_Rows.insert_or_assign(key, std::move(row));
			}
		}
		if (m_UntilScan <= 0)
		{
			m_UntilScan = 1.f;
			m_Scan = std::async(std::launch::async, [this, root = m_BaseDirectory]
								{ return m_Model.Scan(root, AssetRegistry::Get()); });
		}
	}

	void ContentBrowserPanel::OnUpdate(float dt)
	{
		try
		{
			Refresh(dt);
		}
		catch (const std::exception& error)
		{
			m_ScanError = error.what();
		}
		if (!m_Import.valid() || m_Import.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
			return;
		try
		{
			auto result = m_Import.get();
			if (!result)
			{
				m_ImportMessage = result.error();
				return;
			}
			if (!AssetRegistry::Get().RegisterAsset(*result))
			{
				m_ImportMessage = "Conflicting mesh ID or path";
				return;
			}
			if (!AssetManager::Get().ReloadAsset(result->ID))
			{
				m_ImportMessage = "Mesh registered, but upload could not be queued";
				return;
			}
			m_UntilScan = 0;
			m_ImportMessage = "Queued " + result->FilePath.string();
			if (m_Context)
				m_Context->Defer([path = result->FilePath](EditorContext& editor)
									 -> void
								 {
                    if (auto scene = editor.GetScene())
                    {
                        auto entity = scene->CreateEntity(path.stem().string());
                        entity.AddComponent<MeshRendererComponent>();
                        entity.GetComponent<MeshRendererComponent>().MeshPath = path.generic_string();
                        editor.Select(entity);
                    } });
		}
		catch (const std::exception& error)
		{
			m_ImportMessage = error.what();
		}
	}

	void ContentBrowserPanel::OnDrawImGui()
	{
		ImGui::Begin(m_Name.c_str(), &m_IsOpen);

		ImGui::InputTextWithHint("##MeshSource", "Path to a .glb file", m_Source.data(), m_Source.size());
		ImGui::BeginDisabled(m_Import.valid() || !m_Source.front());
		if (ImGui::Button("Import Mesh"))
		{
			try
			{
				m_Import = std::async(std::launch::async, ImportMeshFile, std::filesystem::path(m_Source.data()), m_BaseDirectory);
				m_ImportMessage = "Validating mesh...";
			}
			catch (const std::exception& error)
			{
				m_ImportMessage = error.what();
			}
		}
		ImGui::EndDisabled();
		if (!m_ImportMessage.empty())
			ImGui::TextWrapped("%s", m_ImportMessage.c_str());

		// Top Navigation Bar
		if (!m_CurrentDirectory.empty())
		{
			if (ImGui::Button("<- Back"))
			{
				m_CurrentDirectory = m_CurrentDirectory.parent_path();
			}
			ImGui::SameLine();
		}

		ImGui::Text("Assets/%s", m_CurrentDirectory.generic_string().c_str());
		ImGui::InputTextWithHint("##Search", "Search this folder", m_Filter.data(), m_Filter.size());
		if (ImGui::BeginCombo("Type", m_Type == AssetType::None ? "All" : Utils::AssetTypeToString(m_Type)))
		{
			for (uint8_t index = 0; index < static_cast<uint8_t>(AssetType::Count); ++index)
			{
				const auto type = static_cast<AssetType>(index);
				if (ImGui::Selectable(index ? Utils::AssetTypeToString(type) : "All", type == m_Type))
					m_Type = type;
			}
			ImGui::EndCombo();
		}
		if (!m_ScanError.empty())
			ImGui::TextWrapped("%s", m_ScanError.c_str());
		ImGui::Separator();

		float cellSize = m_ThumbnailSize + m_Padding;
		float panelWidth = ImGui::GetContentRegionAvail().x;
		int columnCount = static_cast<int>(panelWidth / cellSize);
		if (columnCount < 1)
			columnCount = 1;

		ImGui::Columns(columnCount, nullptr, false);

		const auto search = AssetBrowserModel::Fold(m_Filter.data());
		for (const auto& [path, row] : m_Rows)
		{
			if (!row.Matches(m_CurrentDirectory, search, m_Type))
				continue;
			ImGui::PushID(path.generic_string().c_str());
			const char* label = row.Folder ? "Folder" : row.Metadata.Type == AssetType::None ? "File"
																							 : Utils::AssetTypeToString(row.Metadata.Type);
			ImGui::Button(label, ImVec2(m_ThumbnailSize, m_ThumbnailSize));
			if (row.Folder && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				m_CurrentDirectory = path;
				m_Filter.front() = 0;
			}
			ImGui::TextWrapped("%s", path.filename().string().c_str());
			if (!row.Error.empty())
				ImGui::TextWrapped("%s", row.Error.c_str());
			ImGui::NextColumn();
			ImGui::PopID();
		}

		ImGui::Columns(1);

		ImGui::End();
	}
} // namespace Mixture
