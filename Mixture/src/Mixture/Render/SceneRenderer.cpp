#include "mxpch.hpp"
#include "Mixture/Render/SceneRenderer.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Components.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <cstring>
#include <cstdlib>
#include <unordered_set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Mixture
{
	auto SceneView::Extract(Scene& scene, float aspect) -> SceneView
	{
		return scene.Freeze(1, aspect);
	}

	SceneView SceneView::Interpolate(Scene& scene, float aspect, float alpha)
	{
		SceneView view;
		// Compute ViewProjection matrix from active camera in scene
		glm::mat4 viewMatrix(1.0f);
		glm::mat4 projectionMatrix(1.0f);
		glm::vec3 cameraPosition(0.0f, 0.0f, 5.0f);
		bool foundCamera = false;

		scene.Each([&](flecs::entity e, const CameraComponent& camera, const TransformComponent& transform) -> void
				   {
            if (camera.Primary && !foundCamera)
            {
                auto pose = scene.Sample(e.id(), transform, alpha);
                // Local look uses the latest camera orientation without modifying simulation.
                pose.Rotation = transform.Rotation;
                viewMatrix = glm::inverse(pose.GetTransform());
                cameraPosition = pose.Position;
                float camAspect = camera.FixedAspectRatio ? camera.AspectRatio : aspect;
                projectionMatrix = glm::perspective(glm::radians(camera.Fov), camAspect, camera.NearClip, camera.FarClip);
                foundCamera = true;
            } });

		if (!foundCamera)
		{
			viewMatrix = glm::lookAt(glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			projectionMatrix = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 1000.0f);
		}

		auto& camData = view.Camera;
		camData.ViewProjection = projectionMatrix * viewMatrix;
		camData.Position = glm::vec4(cameraPosition.x, cameraPosition.y, cameraPosition.z, 0.0f);

		auto& lightingData = view.Lighting;
		scene.Each([&](flecs::entity e, const LightComponent& light, const TransformComponent& current) -> void
				   {
            if (!light.Enabled || lightingData.Header.x >= MaxSceneLights) return;

            const auto transform = scene.Sample(e.id(), current, alpha);
            SceneLightData& gpuLight = lightingData.Lights[lightingData.Header.x++];
            const glm::vec3 direction = transform.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
            gpuLight.PositionRange = glm::vec4(transform.Position, light.Range);
            gpuLight.DirectionType = glm::vec4(direction, static_cast<float>(light.Type));
            gpuLight.ColorIntensity = glm::vec4(light.Color, light.Intensity);
            gpuLight.SpotAngles = glm::vec4(glm::cos(glm::radians(light.SpotAngle)), 0.0f, 0.0f, 0.0f); });

		std::unordered_map<RHI::ITexture*, RHI::MaterialSnapshot> sampled;
		scene.Each([&](flecs::entity e, const MeshRendererComponent& mesh, const TransformComponent& transform) -> void
				   {
            if (!mesh.Enabled || (!mesh.MaterialAsset && !mesh.MaterialID.IsValid()))
                return;
            Ref<const MeshAsset> geometry;
            if (mesh.MeshID.IsValid() || !mesh.MeshPath.empty())
            {
                const auto id = mesh.MeshID.IsValid() ? mesh.MeshID : AssetRegistry::Get().FindByPath(AssetType::Mesh,mesh.MeshPath).ID;
                if (!id.IsValid())
                    return;
                geometry = std::dynamic_pointer_cast<const MeshAsset>(AssetManager::Get().PinResident(id).Asset);
                if (!geometry || !geometry->VertexBuffer || !geometry->IndexBuffer || geometry->IndexData().empty() ||
                    geometry->IndexData().size() > UINT32_MAX)
                    return;
            }
            const auto pin = mesh.MaterialID.IsValid() ? AssetManager::Get().PinResident(mesh.MaterialID) : RevisionPin{};
            const auto* surface = dynamic_cast<const Material*>(pin.Asset.get());
            auto bindings = pin.Bindings;
            if (!surface)
            {
                surface=mesh.MaterialAsset.get();
                if (!surface)
                    return;
                bindings=surface->Bindings();
            }
            const auto* fileMaterial = dynamic_cast<const RuntimeMaterial*>(surface);
            if (!bindings.Texture)
                bindings.Texture = Material::DefaultTexture();
            auto maps = surface->GetAlbedoMaps();
            if (const auto& image = bindings.Texture->Texture; image && !maps)
            {
                auto [it, first] = sampled.try_emplace(image.get());
                if (first)
                {
                    RHI::MaterialTable table(0);
                    it->second = table.Pin(table.Publish({image}, 0));
                }
                maps = it->second;
            }
            view.Draws.push_back({.Model = scene.Sample(e.id(), transform, alpha).GetTransform(),
                                  .Surface = surface->GetData(),
                                  .AlbedoMaps = std::move(maps), .Bindings = std::move(bindings),
                                  .Vertices = geometry ? geometry->VertexBuffer : nullptr,
                                  .Indices = geometry ? geometry->IndexBuffer : nullptr,
                                  .IndexCount = geometry ? static_cast<uint32_t>(geometry->IndexData().size()) : 0u, .AuthoredFields = fileMaterial ? fileMaterial->AuthoredFields : 0u}); });
		return view;
	}

	bool SceneRenderer::AddPass(RenderGraph& graph, RGResourceHandle output, const SceneView& view,
								const Ref<RHI::IBuffer>& vertices, uint32_t count, uint32_t frameIndex, bool keepAlive)
	{
		m_DrewScene = false;
		const auto& target = graph.GetTextureDesc(output);
		if (!target.Width || !target.Height)
			return false;
		if (m_Frames.size() <= frameIndex)
			m_Frames.resize(frameIndex + 1);
		auto& frame = m_Frames[frameIndex];

		auto update = [&](auto& buffer, auto& previous, const auto& current, const char* name) -> bool
		{
			if (buffer && std::memcmp(&previous, &current, sizeof(current)) == 0)
				return true;
			RHI::BufferDesc desc;
			desc.Size = sizeof(current);
			desc.Usage = RHI::BufferUsage::Uniform;
			desc.DebugName = name;
			auto next = m_Device.CreateBuffer(desc, std::as_bytes(std::span(&current, 1)));
			if (!next)
				return false;
			previous = current;
			buffer = std::move(next);
			return true;
		};
		if (!update(frame.Camera, frame.CameraValues, view.Camera, "CameraUBO") || !update(frame.Lights, frame.LightValues, view.Lighting, "SceneLightingUBO"))
			return false;

		struct Draw
		{
			glm::mat4 Model;
			RHI::IBuffer* Uniform;
			RHI::MaterialSnapshot Maps;
			size_t PipelineIndex;
			RHI::IBuffer* Vertex;
			RHI::IBuffer* Index;
			uint32_t Count;
		};

		Vector<Draw> draws;
		draws.reserve(view.Draws.size());
		// Share identical uploads without changing draw order. Retire unused
		// entries when this completed frame slot is recorded again.
		MaterialBuffers used;

		struct PipelineRequest
		{
			AssetHandle Shader;
			RHI::MaterialMode Mode;
		};

		Vector<PipelineRequest> needed;
		Ref<std::vector<MaterialBindings>> bindings;
		Vector<Ref<RHI::ITexture>> sampled;
		Vector<Ref<RHI::IBuffer>> geometry;
		std::unordered_set<RHI::IBuffer*> buffers;
		std::unordered_set<RHI::ITexture*> declared;
		std::unordered_set<void*> pages;
		const bool supportsIndexing = m_Device.SupportsMaterialIndexing();
		for (const auto& draw : view.Draws)
		{
			if (draw.Vertices || draw.Indices || draw.IndexCount)
			{
				if (!draw.Vertices || !draw.Indices || !draw.IndexCount ||
					draw.IndexCount > draw.Indices->GetSize() / sizeof(uint32_t))
					return false;
				for (const auto& buffer : {draw.Vertices, draw.Indices})
					if (buffers.insert(buffer.get()).second)
						geometry.push_back(buffer);
			}
			else if (!vertices || !count)
				return false;
			MaterialKey key;
			if (draw.Bindings.Shader || (draw.Bindings.Texture && draw.Bindings.Texture != Material::DefaultTexture()))
			{
				if (!bindings)
					bindings = CreateRef<std::vector<MaterialBindings>>();
				bindings->push_back(draw.Bindings);
			}
			const auto mode = draw.AlbedoMaps.Mode(supportsIndexing);
			const auto& shader = draw.Bindings.Shader;
			const AssetHandle handle = shader ? AssetHandle{shader->GetID(), shader->GetMagic()} : AssetHandle{UUID(0), 0};
			const auto existingPipeline = std::ranges::find_if(needed, [&](const auto& request)
															   { return request.Mode == mode && request.Shader == handle; });
			const auto pipelineIndex = static_cast<size_t>(existingPipeline - needed.begin());
			if (existingPipeline == needed.end())
				needed.push_back({handle, mode});
			auto surface = draw.Surface;
			surface.MapIndex = mode == RHI::MaterialMode::Indexed ? draw.AlbedoMaps.Index() : 0;
			if (draw.AuthoredFields)
			{
				const auto* variant = shader ? shader->Variant(mode) : nullptr;
				if (!variant)
				{
					OPAL_WARN("SceneRenderer", "No shader variant for material mode {}", static_cast<unsigned>(mode));
					return false;
				}
				auto packed = PackSurface(surface, draw.AuthoredFields, variant->GetReflectionData());
				if (!packed)
				{
					OPAL_WARN("SceneRenderer", "{}", packed.error());
					return false;
				}
				key = *packed;
			}
			else
				std::memcpy(key.data(), &surface, key.size());
			if (draw.AlbedoMaps && pages.insert(draw.AlbedoMaps.Retain().get()).second)
			{
				graph.Retain(draw.AlbedoMaps.Retain());
				for (const auto& image : draw.AlbedoMaps.Images())
					if (declared.insert(image.get()).second)
						sampled.push_back(image);
			}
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
			draws.push_back({.Model = draw.Model, .Uniform = uniform.get(), .Maps = draw.AlbedoMaps, .PipelineIndex = pipelineIndex, .Vertex = draw.Vertices ? draw.Vertices.get() : vertices.get(), .Index = draw.Indices.get(), .Count = draw.IndexCount ? draw.IndexCount : count});
		}
		frame.Materials = std::move(used);
		if (bindings)
			graph.Retain(bindings);
		if (vertices)
			graph.Retain(vertices);
		graph.Retain(frame.Camera);
		graph.Retain(frame.Lights);

		struct ScenePassData
		{
			RHI::IPipeline** Pipelines;
		};

		RHI::TextureDesc depthDesc;
		depthDesc.Width = target.Width;
		depthDesc.Height = target.Height;
		depthDesc.PixelFormat = RHI::Format::D32_FLOAT;
		depthDesc.Usage = RHI::TextureUsage::DepthStencilAttachment;
		depthDesc.DebugName = "SceneDepthBuffer";

		RGResourceHandle depthResource = graph.CreateResource(keepAlive ? "SceneDepth" + std::to_string(output.ID) : "SceneDepth", depthDesc);

		graph.AddPass<ScenePassData>("GBufferPass", [&](RenderGraphBuilder& builder, ScenePassData& data) -> void
									 {
                builder.AllowParallelRecording();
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

                if (keepAlive)
                    builder.SetRoot(RGRoot::Export);
                builder.Write(colorInfo);
                builder.Write(depthInfo);

                for (const auto& buffer : geometry)
                    builder.ReadGeometry(buffer);
                for (const auto& image : sampled)
                    builder.ReadSampled(image);
                // The graph arena only holds trivial data. Keep the table alive with the frame.
                auto pipelines = CreateRef<Vector<RHI::IPipeline*>>(needed.size());
                data.Pipelines = pipelines->data();
                graph.Retain(pipelines);
                RHI::PipelineDesc desc;
                desc.Rasterizer.cullMode = RHI::CullMode::Back;
                desc.DepthStencil.depthTest = true;
                desc.DepthStencil.depthWrite = true;
                desc.DepthStencil.depthCompareOp = RHI::CompareOp::Less;
                desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT;
                for (size_t i = 0; i < needed.size(); ++i)
                {
                    const auto mode = needed[i].Mode;
                    const auto shader = needed[i].Shader.ID.IsValid() ? needed[i].Shader : builder.ResolveShader("Default.slang");
                    desc.VertexShader = builder.LoadShader(shader, RHI::ShaderStage::Vertex, mode);
                    desc.FragmentShader = builder.LoadShader(shader, RHI::ShaderStage::Fragment, mode);
                    if (desc.VertexShader && desc.FragmentShader)
                        data.Pipelines[i] = builder.CreatePipeline(desc);
                } }, [this, camera = frame.Camera.get(), lights = frame.Lights.get(), draws = std::move(draws)](const RenderGraphRegistry&, const ScenePassData& data, RHI::ICommandList* cmd)
									 {
                RHI::IPipeline* pipeline = nullptr;
                static const bool forceBind = std::getenv("MIXTURE_FORCE_MATERIAL_BIND") != nullptr;
                RHI::IBuffer* bound = nullptr;
                RHI::IBuffer* vertex = nullptr;
                for (const auto& draw : draws)
                {
                    auto* next = data.Pipelines[draw.PipelineIndex];
                    if (!next)
                        continue;
                    if (next != pipeline)
                    {
                        pipeline = next;
                        cmd->BindPipeline(pipeline);
                        vertex = nullptr;
                        cmd->SetUniformBuffer(0, camera, 0);
                        cmd->SetUniformBuffer(0, lights, 2);
                        bound = nullptr;
                    }
                    if (vertex != draw.Vertex)
                    {
                        vertex = draw.Vertex;
                        cmd->BindVertexBuffer(vertex, 0);
                    }
                    if (draw.Maps)
                        cmd->BindMaterial(draw.Maps);
                    if (forceBind || draw.Uniform != bound)
                    {
                        cmd->SetUniformBuffer(0, draw.Uniform, 1);
                        bound = draw.Uniform;
                    }
                    cmd->PushConstants(pipeline, RHI::ShaderStage::Vertex, &draw.Model, sizeof(draw.Model));
                    if (draw.Index)
                    {
                        cmd->BindIndexBuffer(draw.Index);
                        cmd->DrawIndexed(draw.Count,1,0,0,0);
                    }
                    else
                        cmd->Draw(draw.Count, 1, 0, 0);
                }
                if (pipeline)
                    m_DrewScene.store(true, std::memory_order_relaxed); });
		return true;
	}
} // namespace Mixture
