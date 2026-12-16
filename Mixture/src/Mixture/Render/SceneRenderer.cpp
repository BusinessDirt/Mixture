#include "mxpch.hpp"
#include "Mixture/Render/SceneRenderer.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Components.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <cstring>
#include <cstdlib>

namespace Mixture
{
    SceneView SceneView::Extract(Scene& scene, float aspect)
    {
        SceneView view;
        // Compute ViewProjection matrix from active camera in scene
        glm::mat4 viewMatrix(1.0f);
        glm::mat4 projectionMatrix(1.0f);
        glm::vec3 cameraPosition(0.0f, 0.0f, 5.0f);
        bool foundCamera = false;

        scene.Each([&](flecs::entity e, const CameraComponent& camera, const TransformComponent& transform) {
            if (camera.Primary && !foundCamera)
            {
                viewMatrix = glm::inverse(transform.GetTransform());
                cameraPosition = transform.Position;
                float camAspect = camera.FixedAspectRatio ? camera.AspectRatio : aspect;
                projectionMatrix = glm::perspective(glm::radians(camera.Fov), camAspect, camera.NearClip, camera.FarClip);
                foundCamera = true;
            }
        });

        if (!foundCamera)
        {
            viewMatrix = glm::lookAt(glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            projectionMatrix = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 1000.0f);
        }

        auto& camData = view.Camera;
        camData.ViewProjection = projectionMatrix * viewMatrix;
        camData.Position = glm::vec4(cameraPosition.x, cameraPosition.y, cameraPosition.z, 0.0f);

        auto& lightingData = view.Lighting;
        scene.Each([&](flecs::entity, const LightComponent& light, const TransformComponent& transform) {
            if (!light.Enabled || lightingData.Header.x >= MaxSceneLights) return;

            SceneLightData& gpuLight = lightingData.Lights[lightingData.Header.x++];
            const glm::vec3 direction = transform.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
            gpuLight.PositionRange = glm::vec4(transform.Position, light.Range);
            gpuLight.DirectionType = glm::vec4(direction, static_cast<float>(light.Type));
            gpuLight.ColorIntensity = glm::vec4(light.Color, light.Intensity);
            gpuLight.SpotAngles = glm::vec4(glm::cos(glm::radians(light.SpotAngle)), 0.0f, 0.0f, 0.0f);
        });

        scene.Each([&](flecs::entity, const MeshRendererComponent& mesh, const TransformComponent& transform) {
            if (mesh.Enabled && mesh.MaterialAsset)
                view.Draws.push_back({ transform.GetTransform(), mesh.MaterialAsset->GetData() });
        });
        return view;
    }

    bool SceneRenderer::AddPass(RenderGraph& graph, RGResourceHandle output, const SceneView& view,
        const Ref<RHI::IBuffer>& vertices, uint32_t count, uint32_t frameIndex)
    {
        m_DrewScene = false;
        const auto& target = graph.GetTextureDesc(output);
        if (!vertices || !count || !target.Width || !target.Height) return false;
        if (m_Frames.size() <= frameIndex) m_Frames.resize(frameIndex + 1);
        auto& frame = m_Frames[frameIndex];

        auto update = [&](auto& buffer, auto& previous, const auto& current, const char* name) {
            if (buffer && std::memcmp(&previous, &current, sizeof(current)) == 0) return true;
            RHI::BufferDesc desc;
            desc.Size = sizeof(current);
            desc.Usage = RHI::BufferUsage::Uniform;
            desc.DebugName = name;
            auto next = m_Device.CreateBuffer(desc, std::as_bytes(std::span(&current, 1)));
            if (!next) return false;
            previous = current;
            buffer = std::move(next);
            return true;
        };
        if (!update(frame.Camera, frame.CameraValues, view.Camera, "CameraUBO")
            || !update(frame.Lights, frame.LightValues, view.Lighting, "SceneLightingUBO")) return false;

        struct Draw { glm::mat4 Model; RHI::IBuffer* Uniform; };
        Vector<Draw> draws;
        draws.reserve(view.Draws.size());
        // Share identical uploads without changing draw order. Retire unused
        // entries when this completed frame slot is recorded again.
        MaterialBuffers used;
        for (const auto& draw : view.Draws)
        {
            MaterialKey key;
            std::memcpy(key.data(), &draw.Surface, key.size());
            auto [entry, first] = used.try_emplace(key);
            auto& uniform = entry->second;
            if (first)
            {
                auto existing = frame.Materials.find(key);
                if (existing != frame.Materials.end())
                    uniform = std::move(existing->second);
                else
                {
                    RHI::BufferDesc desc;
                    desc.Size = key.size();
                    desc.Usage = RHI::BufferUsage::Uniform;
                    desc.DebugName = "MaterialUBO";
                    uniform = m_Device.CreateBuffer(desc, key);
                }
                if (!uniform)
                {
                    OPAL_ERROR("Core/SceneRenderer",
                        "Failed to create material uniform buffer for draw {}", draws.size());
                    return false;
                }
                graph.Retain(uniform);
            }
            draws.push_back({ draw.Model, uniform.get() });
        }
        frame.Materials = std::move(used);
        graph.Retain(vertices);
        graph.Retain(frame.Camera);
        graph.Retain(frame.Lights);
        struct ScenePassData { RHI::IPipeline* Pipeline; };
        RHI::TextureDesc depthDesc;
        depthDesc.Width = target.Width;
        depthDesc.Height = target.Height;
        depthDesc.PixelFormat = RHI::Format::D32_FLOAT;
        depthDesc.Usage = RHI::TextureUsage::DepthStencilAttachment;
        depthDesc.DebugName = "SceneDepthBuffer";

        RGResourceHandle depthResource = graph.CreateResource("SceneDepth", depthDesc);

        graph.AddPass<ScenePassData>("GBufferPass",
            [&](RenderGraphBuilder& builder, ScenePassData& data)
            {
                RGAttachmentInfo colorInfo;
                colorInfo.Handle = output;
                colorInfo.LoadOp = RHI::LoadOp::Clear;
                colorInfo.ClearColor[0] = 0.05f;
                colorInfo.ClearColor[1] = 0.05f;
                colorInfo.ClearColor[2] = 0.05f;
                colorInfo.ClearColor[3] = 1.0f;

                RGAttachmentInfo depthInfo;
                depthInfo.Handle = depthResource;
                depthInfo.LoadOp = RHI::LoadOp::Clear;
                depthInfo.StoreOp = RHI::StoreOp::DontCare;
                depthInfo.DepthClearValue = 1.0f;

                builder.Write(colorInfo);
                builder.Write(depthInfo);

                RHI::PipelineDesc desc;
                desc.VertexShader = builder.LoadShader("Default.slang", RHI::ShaderStage::Vertex);
                desc.FragmentShader = builder.LoadShader("Default.slang", RHI::ShaderStage::Fragment);
                desc.Rasterizer.cullMode = RHI::CullMode::Back;
                desc.DepthStencil.depthTest = true;
                desc.DepthStencil.depthWrite = true;
                desc.DepthStencil.depthCompareOp = RHI::CompareOp::Less;
                desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT;
                data.Pipeline = desc.VertexShader && desc.FragmentShader ? builder.CreatePipeline(desc) : nullptr;
            },
            [this, camera = frame.Camera.get(), lights = frame.Lights.get(), vertex = vertices.get(),
                count, draws = std::move(draws)](const RenderGraphRegistry&, const ScenePassData& data,
                    RHI::ICommandList* cmd)
            {
                if (!data.Pipeline) return;
                cmd->BindPipeline(data.Pipeline);
                cmd->BindVertexBuffer(vertex, 0);
                cmd->SetUniformBuffer(0, camera, 0);
                cmd->SetUniformBuffer(0, lights, 2);
                static const bool forceBind = std::getenv("MIXTURE_FORCE_MATERIAL_BIND") != nullptr;
                RHI::IBuffer* bound = nullptr;
                for (const auto& draw : draws)
                {
                    if (forceBind || draw.Uniform != bound)
                    {
                        cmd->SetUniformBuffer(0, draw.Uniform, 1);
                        bound = draw.Uniform;
                    }
                    cmd->PushConstants(data.Pipeline, RHI::ShaderStage::Vertex, &draw.Model, sizeof(draw.Model));
                    cmd->Draw(count, 1, 0, 0);
                    m_DrewScene = true;
                }
            });
        return true;
    }
}
