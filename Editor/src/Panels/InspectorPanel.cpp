#include "Panels/InspectorPanel.hpp"

#include "ScriptEditing.hpp"
#include <imgui.h>
#include <cstring>
#include <imgui_internal.h>
#include <typeinfo>
#include <type_traits>

namespace Mixture
{
	namespace
	{
		bool DrawScriptParameters(MeshRendererComponent& mesh, std::array<char, 65>& name)
		{
			auto& fields = mesh.ScriptParameters;
			bool changed = false;
			float speed = fields.contains("speed") ? fields.at("speed") : 1.f;
			ImGui::BeginDisabled(fields.size() >= 32 && !fields.contains("speed"));
			if (ImGui::DragFloat("Speed", &speed, 0.05f, 0, 100, "%.3f", ImGuiSliderFlags_AlwaysClamp))
				changed |= SetScriptParameter(mesh, "speed", speed);
			ImGui::EndDisabled();
			int index = 0;
			for (auto it = fields.begin(); it != fields.end();)
			{
				if (it->first == "speed")
				{
					++it;
					continue;
				}
				ImGui::PushID(index++);
				ImGui::TextUnformatted(it->first.c_str());
				float value = it->second;
				if (ImGui::DragFloat("##value", &value, .05f))
					changed |= SetScriptParameter(mesh, it->first, value);
				ImGui::SameLine();
				if (ImGui::SmallButton("Remove"))
				{
					it = fields.erase(it);
					changed = true;
				}
				else
					++it;
				ImGui::PopID();
			}
			ImGui::InputText("Parameter", name.data(), name.size());
			ImGui::BeginDisabled(!name.front() || fields.size() >= 32 || fields.contains(name.data()) || std::string_view(name.data()) == "speed");
			if (ImGui::Button("Add float") && SetScriptParameter(mesh, name.data(), 1.f))
			{
				name.fill(0);
				changed = true;
			}
			ImGui::EndDisabled();
			return changed;
		}
	} // namespace

	InspectorPanel::InspectorPanel(Ref<EditorContext> context)
		: IEditorPanel("Inspector", true), m_Context(std::move(context))
	{
	}

	void InspectorPanel::OnDrawImGui()
	{
		ImGui::Begin(m_Name.c_str(), &m_IsOpen);

		if (m_Context)
		{
			if (ImGui::Button("Undo assignment"))
				m_Context->Defer([](EditorContext& editor)
								 { editor.UndoAssignment(); });
			ImGui::SameLine();
			if (ImGui::Button("Redo assignment"))
				m_Context->Defer([](EditorContext& editor)
								 { editor.RedoAssignment(); });
		}

		Entity selectedEntity = m_Context ? m_Context->GetSelectedEntity() : Entity{};

		if (selectedEntity.IsValid())
		{
			DrawComponents(selectedEntity);
		}
		else
		{
			ImGui::TextDisabled("No Entity Selected");
		}

		ImGui::End();
	}

	template <typename T, typename UIFunc>
	void InspectorPanel::DrawComponentUI(const std::string& name, Entity entity, UIFunc uiFunc)
	{
		if (!entity.HasComponent<T>())
			return;

		const ImGuiTreeNodeFlags treeNodeFlags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding;

		auto component = entity.GetComponent<T>();
		ImVec2 contentRegionAvailable = ImGui::GetContentRegionAvail();

		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{4.0f, 4.0f});
		float lineHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;
		ImGui::Separator();

		bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(typeid(T).hash_code()), treeNodeFlags, "%s", name.c_str());
		ImGui::PopStyleVar();

		bool removeComponent = false;
		ImGui::SameLine(contentRegionAvailable.x - lineHeight * 0.5f);
		if (ImGui::Button("+", ImVec2{lineHeight, lineHeight}))
		{
			ImGui::OpenPopup("ComponentSettings");
		}

		if (ImGui::BeginPopup("ComponentSettings"))
		{
			if (ImGui::MenuItem("Remove Component"))
			{
				removeComponent = true;
			}
			ImGui::EndPopup();
		}

		if (open)
		{
			if (uiFunc(component))
			{
				m_Context->Defer([entity, component](EditorContext& context) mutable
								 {
                    if (!entity.IsValid() || !entity.HasComponent<T>())
                        return;
                    if constexpr (std::is_same_v<T, TransformComponent>)
                        context.GetScene()->Teleport(entity, component);
                    else
                        entity.GetComponent<T>() = component; });
			}
			ImGui::TreePop();
		}

		if (removeComponent)
		{
			m_Context->Defer([entity](EditorContext&) mutable
							 {
                if (entity.IsValid() && entity.HasComponent<T>())
                    entity.RemoveComponent<T>(); });
		}
	}

	void InspectorPanel::DrawComponents(Entity entity)
	{
		// Tag / Active state Component UI
		if (entity.HasComponent<TagComponent>())
		{
			auto tag = entity.GetComponent<TagComponent>();

			bool changed = ImGui::Checkbox("##Active", &tag.Active);
			ImGui::SameLine();

			char buffer[256];
			memset(buffer, 0, sizeof(buffer));
			strncpy(buffer, tag.Name.c_str(), sizeof(buffer) - 1);
			if (ImGui::InputText("##Name", buffer, sizeof(buffer)))
			{
				tag.Name = std::string(buffer);
				changed = true;
			}
			if (changed)
				m_Context->Defer([entity, tag](EditorContext&) mutable
								 {
                    if (entity.IsValid() && entity.HasComponent<TagComponent>())
                        entity.GetComponent<TagComponent>() = tag; });
		}

		// Transform Component UI
		DrawComponentUI<TransformComponent>("Transform", entity, [](TransformComponent& transform)
											{
            const auto previous = transform;
            DrawVec3Control("Position", transform.Position);
            glm::vec3 rotationDeg = glm::degrees(transform.GetRotationEuler());
            DrawVec3Control("Rotation", rotationDeg);
            if (rotationDeg != glm::degrees(previous.GetRotationEuler()))
                transform.SetRotationEuler(glm::radians(rotationDeg));
            DrawVec3Control("Scale", transform.Scale, 1.0f);
            return transform.Position != previous.Position || transform.Rotation != previous.Rotation ||
                   transform.Scale != previous.Scale; });

		// Mesh Renderer Component UI
		DrawComponentUI<MeshRendererComponent>("Mesh Renderer", entity, [this, id = entity.GetUUID()](MeshRendererComponent& meshRenderer)
											   {
            bool changed = ImGui::Checkbox("Enabled", &meshRenderer.Enabled);

            const auto slot=[&](const char* label,AssetType type,UUID current)
            {
                ImGui::PushID(label);
                const auto name=current.IsValid()?AssetRegistry::Get().GetPath(current).string():std::string{};
                ImGui::Button(label);
                if (ImGui::BeginDragDropTarget())
                {
                    if (const auto* payload=ImGui::AcceptDragDropPayload("MIXTURE_ASSET"); payload && payload->DataSize==sizeof(AssetDrag))
                    {
                        AssetDrag value{};
                        std::memcpy(&value,payload->Data,sizeof(value));
                        if (value.Type==type)
                            m_Context->Defer([id,value](EditorContext& editor){ editor.Assign(id,value); });
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::SameLine();
                ImGui::TextWrapped("%s",current.IsValid()?(name.empty()?"Missing":name.c_str()):"Drop an asset");
                ImGui::PopID();
            };
            slot("Mesh",AssetType::Mesh,meshRenderer.MeshID);
            slot("Material",AssetType::Material,meshRenderer.MaterialID);
            slot("Trigger clip", AssetType::AudioClip, meshRenderer.TriggerClip);
            slot("Player script", AssetType::Script, meshRenderer.ScriptID);
            if (meshRenderer.ScriptID.IsValid())
                changed |= DrawScriptParameters(meshRenderer,m_ParameterName);
            ImGui::BeginDisabled(meshRenderer.MeshID.IsValid());
            char pathBuf[256];
            memset(pathBuf, 0, sizeof(pathBuf));
            strncpy(pathBuf, meshRenderer.MeshPath.c_str(), sizeof(pathBuf) - 1);
            if (ImGui::InputText("Mesh Path", pathBuf, sizeof(pathBuf)))
            {
                changed = true;
                meshRenderer.MeshPath = std::string(pathBuf);
            }

            ImGui::EndDisabled();
            if (meshRenderer.MaterialID.IsValid())
                return changed;
            if (!meshRenderer.MaterialAsset)
            {
                if (ImGui::Button("Create Material"))
                {
                    changed = true;
                    meshRenderer.MaterialAsset = Material::Create("New Material");
                }
            }
            else
            {
                if (ImGui::TreeNodeEx("Material Properties", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    const auto& matData = static_cast<const Material&>(*meshRenderer.MaterialAsset).GetData();
                    glm::vec4 albedoColor = matData.AlbedoColor;
                    float roughness = matData.Roughness;
                    float metallic = matData.Metallic;
                    glm::vec3 emissionColor = matData.EmissionColor;
                    float emissionIntensity = matData.EmissionIntensity;
                    glm::vec2 tiling = matData.Tiling;

                    if (ImGui::ColorEdit4("Albedo Color", &albedoColor.x))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, albedoColor](EditorContext&) { material->SetAlbedoColor(albedoColor); });
                    if (ImGui::SliderFloat("Roughness", &roughness, 0.0f, 1.0f))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, roughness](EditorContext&) { material->SetRoughness(roughness); });
                    if (ImGui::SliderFloat("Metallic", &metallic, 0.0f, 1.0f))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, metallic](EditorContext&) { material->SetMetallic(metallic); });
                    if (ImGui::ColorEdit3("Emission Color", &emissionColor.x))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, emissionColor](EditorContext&) { material->SetEmissionColor(emissionColor); });
                    if (ImGui::DragFloat("Emission Intensity", &emissionIntensity, 0.1f, 0.0f, 100.0f))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, emissionIntensity](EditorContext&) { material->SetEmissionIntensity(emissionIntensity); });
                    if (ImGui::DragFloat2("Tiling", &tiling.x, 0.1f))
                        m_Context->Defer([material = meshRenderer.MaterialAsset, tiling](EditorContext&) { material->SetTiling(tiling); });

                    ImGui::TreePop();
                }
            }
            return changed; });

		// Light Component UI
		DrawComponentUI<LightComponent>("Light Component", entity, [](LightComponent& light)
										{
            bool changed = ImGui::ColorEdit3("Light Color", &light.Color.x);
            changed |= ImGui::DragFloat("Intensity", &light.Intensity, 0.1f, 0.0f, 100.0f);
            changed |= ImGui::DragFloat("Range", &light.Range, 0.1f, 0.0f, 1000.0f);

            const char* lightTypeNames[] = { "Directional", "Point", "Spot" };
            int currentType = static_cast<int>(light.Type);
            if (ImGui::Combo("Type", &currentType, lightTypeNames, 3))
            {
                changed = true;
                light.Type = static_cast<LightType>(currentType);
            }

            if (light.Type == LightType::Spot)
            {
                changed |= ImGui::SliderFloat("Spot Angle", &light.SpotAngle, 1.0f, 179.0f);
            }

            changed |= ImGui::Checkbox("Enabled", &light.Enabled);
            return changed; });

		// Camera Component UI
		DrawComponentUI<CameraComponent>("Camera Component", entity, [](CameraComponent& camera)
										 {
            bool changed = ImGui::SliderFloat("Field Of View", &camera.Fov, 10.0f, 120.0f);
            changed |= ImGui::DragFloat("Near Clip", &camera.NearClip, 0.01f, 0.001f, 10.0f);
            changed |= ImGui::DragFloat("Far Clip", &camera.FarClip, 10.0f, 10.0f, 10000.0f);
            changed |= ImGui::Checkbox("Primary Camera", &camera.Primary);
            changed |= ImGui::Checkbox("Fixed Aspect Ratio", &camera.FixedAspectRatio);
            if (camera.FixedAspectRatio)
            {
                changed |= ImGui::DragFloat("Aspect Ratio", &camera.AspectRatio, 0.01f, 0.1f, 10.0f);
            }
            return changed; });

		ImGui::Dummy(ImVec2(0.0f, 10.0f));

		// Add Component Button & Popup
		if (ImGui::Button("Add Component", ImVec2(-1, 0)))
		{
			ImGui::OpenPopup("AddComponentPopup");
		}

		if (ImGui::BeginPopup("AddComponentPopup"))
		{
			if (!entity.HasComponent<MeshRendererComponent>() && ImGui::MenuItem("Mesh Renderer"))
			{
				m_Context->Defer([entity](EditorContext&) mutable
								 {
                    if (entity.IsValid() && !entity.HasComponent<MeshRendererComponent>())
                        entity.AddComponent<MeshRendererComponent>(); });
				ImGui::CloseCurrentPopup();
			}
			if (!entity.HasComponent<LightComponent>() && ImGui::MenuItem("Light Component"))
			{
				m_Context->Defer([entity](EditorContext&) mutable
								 {
                    if (entity.IsValid() && !entity.HasComponent<LightComponent>())
                        entity.AddComponent<LightComponent>(); });
				ImGui::CloseCurrentPopup();
			}
			if (!entity.HasComponent<CameraComponent>() && ImGui::MenuItem("Camera Component"))
			{
				m_Context->Defer([entity](EditorContext&) mutable
								 {
                    if (entity.IsValid() && !entity.HasComponent<CameraComponent>())
                        entity.AddComponent<CameraComponent>(); });
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}

	void InspectorPanel::DrawVec3Control(const std::string& label, glm::vec3& values, float resetValue, float columnWidth)
	{
		ImGuiIO& io = ImGui::GetIO();
		auto boldFont = io.Fonts->Fonts[0];

		ImGui::PushID(label.c_str());

		ImGui::Columns(2);
		ImGui::SetColumnWidth(0, columnWidth);
		ImGui::Text("%s", label.c_str());
		ImGui::NextColumn();

		ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{0.0f, 0.0f});

		float lineHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;
		ImVec2 buttonSize = {lineHeight + 3.0f, lineHeight};

		// X Axis
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.8f, 0.1f, 0.15f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.9f, 0.2f, 0.2f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.8f, 0.1f, 0.15f, 1.0f});
		ImGui::PushFont(boldFont);
		if (ImGui::Button("X", buttonSize))
			values.x = resetValue;
		ImGui::PopFont();
		ImGui::PopStyleColor(3);

		ImGui::SameLine();
		ImGui::DragFloat("##X", &values.x, 0.1f, 0.0f, 0.0f, "%.2f");
		ImGui::PopItemWidth();
		ImGui::SameLine();

		// Y Axis
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.2f, 0.7f, 0.2f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.3f, 0.8f, 0.3f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.2f, 0.7f, 0.2f, 1.0f});
		ImGui::PushFont(boldFont);
		if (ImGui::Button("Y", buttonSize))
			values.y = resetValue;
		ImGui::PopFont();
		ImGui::PopStyleColor(3);

		ImGui::SameLine();
		ImGui::DragFloat("##Y", &values.y, 0.1f, 0.0f, 0.0f, "%.2f");
		ImGui::PopItemWidth();
		ImGui::SameLine();

		// Z Axis
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.1f, 0.25f, 0.8f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.2f, 0.35f, 0.9f, 1.0f});
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.1f, 0.25f, 0.8f, 1.0f});
		ImGui::PushFont(boldFont);
		if (ImGui::Button("Z", buttonSize))
			values.z = resetValue;
		ImGui::PopFont();
		ImGui::PopStyleColor(3);

		ImGui::SameLine();
		ImGui::DragFloat("##Z", &values.z, 0.1f, 0.0f, 0.0f, "%.2f");
		ImGui::PopItemWidth();

		ImGui::PopStyleVar();
		ImGui::Columns(1);

		ImGui::PopID();
	}
} // namespace Mixture
