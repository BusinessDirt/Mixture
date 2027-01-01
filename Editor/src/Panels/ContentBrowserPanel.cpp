#include "Panels/ContentBrowserPanel.hpp"

#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Scene/Components.hpp"
#include <chrono>
#include <unordered_set>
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
		m_VisibleTextures.clear();
		m_Previews = ThumbnailCache();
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
			const auto importedID = result->ID;
			m_ImportMessage = "Queued " + result->FilePath.string();
			if (m_Context)
				m_Context->Defer([path = result->FilePath, importedID](EditorContext& editor)
									 -> void
								 {
                    if (auto scene = editor.GetScene())
                    {
                        auto entity = scene->CreateEntity(path.stem().string());
                        entity.AddComponent<MeshRendererComponent>();
                        entity.GetComponent<MeshRendererComponent>().MeshID = importedID;
                        editor.Select(entity);
                    } });
		}
		catch (const std::exception& error)
		{
			m_ImportMessage = error.what();
		}
	}

	void ContentBrowserPanel::MoveSelection(bool trash)
	{
		auto& registry = AssetRegistry::Get();
		const auto existing = registry.GetMetadata(m_Target.ID);
		if (existing.Type != m_Target.Type || existing.FilePath != m_Target.FilePath)
		{
			m_ImportMessage = "Asset changed since selection";
			return;
		}
		const auto target = trash ? std::filesystem::path{} : std::filesystem::path(m_Destination.data());
		if (!trash && (target.empty() || registry.FindByPath(existing.Type, target).ID.IsValid()))
		{
			m_ImportMessage = "Choose an unused destination";
			return;
		}
		const auto moved = AssetSerializer::MovePair(m_BaseDirectory, existing, target);
		if (!moved)
		{
			m_ImportMessage = moved.error();
			return;
		}
		if (trash)
			AssetManager::Get().ForgetDeleted(existing);
		else
		{
			AssetManager::Get().CancelLoad(existing.ID);
			registry.UnregisterAsset(existing.ID);
		}
		m_ImportMessage = "Moved to .Trash";
		if (!trash)
		{
			m_Target.FilePath = target;
			if (registry.RegisterAsset(m_Target))
			{
				registry.AddRedirector(existing.Type, existing.FilePath, target);
				m_ImportMessage = "Moved to " + target.generic_string();
			}
			else
				m_ImportMessage = "Moved on disk but catalog registration failed";
		}
		m_UntilScan = 0;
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

		std::unordered_set<UUID> visible;
		bool showMove = false, showTrash = false;
		const auto search = AssetBrowserModel::Fold(m_Filter.data());
		for (const auto& [path, row] : m_Rows)
		{
			if (!row.Matches(m_CurrentDirectory, search, m_Type))
				continue;
			ImGui::PushID(path.generic_string().c_str());
			const char* label = row.Folder ? "Folder" : row.Metadata.Type == AssetType::None ? "File"
																							 : Utils::AssetTypeToString(row.Metadata.Type);
			ImGui::Button(label, ImVec2(m_ThumbnailSize, m_ThumbnailSize));
			if (row.Metadata.Type == AssetType::Texture && row.Metadata.ID.IsValid() && ImGui::IsItemVisible() && visible.size() < 32)
			{
				const auto id = row.Metadata.ID;
				visible.insert(id);
				auto& manager = AssetManager::Get();
				if (!m_VisibleTextures.contains(id))
					m_VisibleTextures.emplace(id, manager.RequestAsset(id));
				const auto pin = manager.PinResident(id);
				if (const auto texture = std::dynamic_pointer_cast<const TextureAsset>(pin.Asset))
				{
					if (const auto* image = m_Previews.Preview(*texture, pin.Revision))
					{
						const auto origin = ImGui::GetItemRectMin();
						const auto step = m_ThumbnailSize / ThumbnailCache::Side;
						auto* draw = ImGui::GetWindowDrawList();
						for (size_t i = 0; i < image->size(); ++i)
						{
							const auto& c = (*image)[i];
							const auto x = origin.x + static_cast<float>(i % ThumbnailCache::Side) * step;
							const auto y = origin.y + static_cast<float>(i / ThumbnailCache::Side) * step;
							draw->AddRectFilled({x, y}, {x + step, y + step}, IM_COL32(c[0], c[1], c[2], c[3]));
						}
					}
				}
			}
			if (!row.Folder && row.Error.empty() && row.Metadata.ID.IsValid() &&
				(row.Metadata.Type == AssetType::Mesh || row.Metadata.Type == AssetType::Material || row.Metadata.Type == AssetType::AudioClip || row.Metadata.Type == AssetType::Shader || row.Metadata.Type == AssetType::Script) && ImGui::BeginDragDropSource())
			{
				const AssetDrag payload{row.Metadata.ID, row.Metadata.Type};
				ImGui::SetDragDropPayload("MIXTURE_ASSET", &payload, sizeof(payload));
				ImGui::TextUnformatted(path.filename().string().c_str());
				ImGui::EndDragDropSource();
			}
			if (!row.Folder && row.Metadata.ID.IsValid() && ImGui::BeginPopupContextItem())
			{
				showMove = ImGui::MenuItem("Move...");
				showTrash = ImGui::MenuItem("Move to Trash...");
				if (showMove || showTrash)
				{
					m_Target = row.Metadata;
					m_Destination.front() = 0;
				}
				ImGui::EndPopup();
			}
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

		std::erase_if(m_VisibleTextures, [&](const auto& pair)
					  { return !visible.contains(pair.first); });
		ImGui::Columns(1);
		if (showMove)
			ImGui::OpenPopup("Move asset");
		if (showTrash)
			ImGui::OpenPopup("Move to Trash");
		if (ImGui::BeginPopupModal("Move asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Destination inside %s", Utils::AssetTypeToString(m_Target.Type));
			ImGui::InputText("Path", m_Destination.data(), m_Destination.size());
			if (ImGui::Button("Move"))
			{
				MoveSelection(false);
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
				ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		if (ImGui::BeginPopupModal("Move to Trash", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			unsigned references = 0;
			if (m_Context && m_Context->GetScene())
				m_Context->GetScene()->Each([&](const MeshRendererComponent& mesh)
											{
                    if (mesh.MeshID==m_Target.ID || mesh.MaterialID==m_Target.ID || mesh.TriggerClip==m_Target.ID || mesh.ScriptID==m_Target.ID)
                        ++references; });
			ImGui::Text("Move %s and its sidecar to .Trash?", m_Target.FilePath.string().c_str());
			ImGui::Text("Current scene references: %u. Other files may also reference this asset.", references);
			if (ImGui::Button("Move to Trash"))
			{
				MoveSelection(true);
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
				ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}

		ImGui::End();
	}
} // namespace Mixture
