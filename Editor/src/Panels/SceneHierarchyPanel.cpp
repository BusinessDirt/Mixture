#include "Panels/SceneHierarchyPanel.hpp"

#include <imgui.h>
#include <algorithm>

namespace Mixture
{
	SceneHierarchyPanel::SceneHierarchyPanel(Ref<EditorContext> context)
		: IEditorPanel("Scene Hierarchy", true), m_Context(std::move(context))
	{
	}

	SceneHierarchyPanel::SceneHierarchyPanel(Ref<Scene> scene)
		: SceneHierarchyPanel(CreateRef<EditorContext>(std::move(scene)))
	{
	}

	void SceneHierarchyPanel::SetContext(const Ref<Scene>& scene)
	{
		m_Context->SetScene(scene);
	}

	Entity SceneHierarchyPanel::CreateEntity(const std::string& name)
	{
		return GetContext() ? GetContext()->CreateEntity(name) : Entity{};
	}

	void SceneHierarchyPanel::DeleteEntity(Entity entity)
	{
		if (GetSelectedEntity() == entity)
		{
			ClearSelection();
		}

		if (GetContext() && entity.GetScene() == GetContext().get() && entity.IsValid())
		{
			GetContext()->DestroyEntity(entity);
		}
	}

	void SceneHierarchyPanel::SetSelectedEntity(Entity entity)
	{
		m_Context->Select(entity);
	}

	void SceneHierarchyPanel::ClearSelection()
	{
		m_Context->Select({});
	}

	void SceneHierarchyPanel::OnDrawImGui()
	{
		ImGui::Begin(m_Name.c_str(), &m_IsOpen);

		if (!GetContext())
		{
			ImGui::TextDisabled("No Active Scene Context");
			ImGui::End();
			return;
		}

		auto rootEntities = GetContext()->GetRootEntities();
		for (auto& entity : rootEntities)
		{
			DrawEntityNode(entity);
		}

		// Clear selection when clicking blank space inside window
		if (ImGui::IsMouseDown(0) && ImGui::IsWindowHovered())
		{
			ClearSelection();
		}

		// Right-click context menu on blank space
		if (ImGui::BeginPopupContextWindow(nullptr, ImGuiPopupFlags_NoOpenOverItems | ImGuiPopupFlags_MouseButtonRight))
		{
			if (ImGui::MenuItem("Create Empty Entity"))
			{
                m_Context->Defer([](EditorContext& context)
                {
                    auto newEntity = context.GetScene()->CreateEntity("Empty Entity");
                    context.Select(newEntity);
                });
			}
			if (ImGui::MenuItem("Create 3D Object (Cube)"))
			{
                m_Context->Defer([](EditorContext& context)
                {
                    auto cube = context.GetScene()->CreateEntity("Cube");
                    cube.AddComponent<MeshRendererComponent>();
                    context.Select(cube);
                });
			}
			if (ImGui::MenuItem("Create Point Light"))
			{
                m_Context->Defer([](EditorContext& context)
                {
                    auto light = context.GetScene()->CreateEntity("Point Light");
                    light.AddComponent<LightComponent>();
                    context.Select(light);
                });
			}
			if (ImGui::MenuItem("Create Camera"))
			{
                m_Context->Defer([](EditorContext& context)
                {
                    auto camera = context.GetScene()->CreateEntity("Main Camera");
                    camera.AddComponent<CameraComponent>();
                    context.Select(camera);
                });
			}
			ImGui::EndPopup();
		}

		ImGui::End();
	}

	void SceneHierarchyPanel::DrawEntityNode(Entity entity)
	{
		if (!entity.IsValid())
			return;

		std::string name = "Entity";
		if (entity.HasComponent<TagComponent>())
		{
			name = entity.GetComponent<TagComponent>().Name;
		}

		ImGuiTreeNodeFlags flags = (GetSelectedEntity() == entity ? ImGuiTreeNodeFlags_Selected : 0) | ImGuiTreeNodeFlags_OpenOnArrow;
		flags |= ImGuiTreeNodeFlags_SpanAvailWidth;

		auto children = entity.GetChildren();
		if (children.empty())
		{
			flags |= ImGuiTreeNodeFlags_Leaf;
		}

		bool opened = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity.GetID())), flags, "%s", name.c_str());

		if (ImGui::IsItemClicked())
		{
			SetSelectedEntity(entity);
		}

		bool entityDeleted = false;
		if (ImGui::BeginPopupContextItem())
		{
			if (ImGui::MenuItem("Create Child Entity"))
			{
                m_Context->Defer([entity](EditorContext& context)
                {
                    if (!entity.IsValid()) return;
                    auto child = context.GetScene()->CreateEntity("Child Entity");
                    child.SetParent(entity);
                    context.Select(child);
                });
			}

			if (entity.HasParent() && ImGui::MenuItem("Unparent"))
			{
				m_Context->Defer([entity](EditorContext&) mutable
                {
                    if (entity.IsValid()) entity.RemoveParent();
                });
			}

			if (ImGui::MenuItem("Delete Entity"))
			{
				entityDeleted = true;
			}
			ImGui::EndPopup();
		}

		if (opened)
		{
			for (auto& child : children)
			{
				DrawEntityNode(child);
			}
			ImGui::TreePop();
		}

		if (entityDeleted)
		{
			m_Context->Defer([entity](EditorContext& context)
            {
                if (!entity.IsValid()) return;
                if (context.GetSelectedEntity() == entity)
                    context.Select({});
                context.GetScene()->DestroyEntity(entity);
            });
		}
	}
} // namespace Mixture
