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
		: IEditorPanel("Content Browser", true), m_Context(std::move(context)), m_BaseDirectory(std::move(assetsPath)), m_CurrentDirectory(m_BaseDirectory)
	{
		if (!std::filesystem::exists(m_BaseDirectory))
		{
			std::filesystem::create_directories(m_BaseDirectory);
		}
	}

	void ContentBrowserPanel::OnDetach()
	{
		if (m_Import.valid())
		{
			m_Import.wait();
			m_Import = {};
		}
	}

	void ContentBrowserPanel::OnUpdate(float)
	{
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
			m_ImportMessage = "Queued " + result->FilePath.string();
			if (m_Context)
				m_Context->Defer([path = result->FilePath](EditorContext& editor)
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
		if (m_CurrentDirectory != m_BaseDirectory)
		{
			if (ImGui::Button("<- Back"))
			{
				m_CurrentDirectory = m_CurrentDirectory.parent_path();
			}
			ImGui::SameLine();
		}

		std::string relPath = std::filesystem::relative(m_CurrentDirectory, m_BaseDirectory).string();
		ImGui::Text("Assets/%s", relPath == "." ? "" : relPath.c_str());

		ImGui::Separator();

		float cellSize = m_ThumbnailSize + m_Padding;
		float panelWidth = ImGui::GetContentRegionAvail().x;
		int columnCount = static_cast<int>(panelWidth / cellSize);
		if (columnCount < 1)
			columnCount = 1;

		ImGui::Columns(columnCount, nullptr, false);

		if (std::filesystem::exists(m_CurrentDirectory))
		{
			for (auto& directoryEntry : std::filesystem::directory_iterator(m_CurrentDirectory))
			{
				const auto& path = directoryEntry.path();
				std::string filenameString = path.filename().string();

				ImGui::PushID(filenameString.c_str());

				bool isDirectory = directoryEntry.is_directory();
				const char* icon = isDirectory ? "[Dir]" : "[File]";

				if (!isDirectory)
				{
					std::string ext = path.extension().string();
					if (ext == ".png" || ext == ".jpg" || ext == ".dds")
						icon = "[Tex]";
					else if (ext == ".slang" || ext == ".spv" || ext == ".glsl")
						icon = "[Shd]";
					else if (ext == ".glb" || ext == ".gltf" || ext == ".obj" || ext == ".fbx")
						icon = "[Mesh]";
				}

				ImGui::Button(icon, ImVec2(m_ThumbnailSize, m_ThumbnailSize));

				if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
				{
					if (isDirectory)
					{
						m_CurrentDirectory /= path.filename();
					}
				}

				ImGui::TextWrapped("%s", filenameString.c_str());

				ImGui::NextColumn();
				ImGui::PopID();
			}
		}

		ImGui::Columns(1);

		ImGui::End();
	}
} // namespace Mixture
