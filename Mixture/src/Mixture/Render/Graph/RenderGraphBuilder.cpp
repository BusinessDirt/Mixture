#include "mxpch.hpp"
#include "Mixture/Render/Graph/RenderGraphBuilder.hpp"

#include "Mixture/Render/Graph/RenderGraph.hpp"
#include "Mixture/Render/PipelineCache.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Assets/AssetManager.hpp"

#include <stdexcept>

namespace Mixture
{
	RenderGraphBuilder::RenderGraphBuilder(RenderGraph& graph, RGPassNode& passNode)
		: m_Graph(graph), m_PassNode(passNode)
	{
	}

	auto RenderGraphBuilder::Read(RGResourceHandle handle) -> RGResourceHandle
	{
		if (!handle.IsValid())
			throw std::out_of_range("RenderGraphBuilder::Read received an invalid handle");

		const auto type = m_Graph.GetResourceNode(handle).Type;
		if (type == RGResourceType::Texture || type == RGResourceType::ImportedTexture)
			m_Graph.AddTextureUsage(handle, RHI::TextureUsage::Sampled);
		m_PassNode.Reads.push_back(handle);
		return handle;
	}

	ResourceVersion RenderGraphBuilder::WriteVersion(RGResourceHandle handle, UseRange range)
	{
		Write(handle);
		const ResourceVersion version{handle, m_Graph.m_Plan.Passes.size() - 1};
		m_PassNode.Versions.push_back({version, range, true});
		return version;
	}

	void RenderGraphBuilder::ReadVersion(ResourceVersion version, UseRange range)
	{
		Read(version.Resource);
		m_PassNode.Versions.push_back({version, range, false});
	}

	void RenderGraphBuilder::ReadSampled(RHI::ITexture& texture)
	{
		auto& resources = m_Graph.m_Plan.Resources;
		auto existing = std::ranges::find_if(resources, [&](const auto& node)
											 { return node.ExternalTexture == &texture; });
		if (existing != resources.end())
		{
			Read(existing->Handle);
			return;
		}
		auto handle = m_Graph.ImportResource("SceneMaterial" + std::to_string(resources.size()), &texture);
		resources.at(handle.ID).TextureDesc.InitialState = RHI::ResourceState::ShaderResource;
		Read(handle);
	}

	void RenderGraphBuilder::ReadSampled(const Ref<RHI::ITexture>& texture)
	{
		if (!texture)
			throw std::invalid_argument("Cannot sample a null texture");
		auto& resources = m_Graph.m_Plan.Resources;
		for (auto& node : resources)
		{
			if (node.ExternalTexture != texture.get())
				continue;
			if (!m_Graph.m_Imports.contains(node.Handle.ID))
			{
				node.TextureDesc.InitialState = RHI::ResourceState::Undefined;
				m_Graph.m_Imports.emplace(node.Handle.ID, RenderGraph::PersistentImport{texture->History(), RHI::ExternalState::HostReady()});
				m_Graph.Retain(texture);
			}
			Read(node.Handle);
			return;
		}
		Read(m_Graph.ImportResource("SceneMaterial" + std::to_string(resources.size()), texture,
									RHI::ExternalState::HostReady()));
	}

	void RenderGraphBuilder::ReadGeometry(const Ref<RHI::IBuffer>& buffer)
	{
		if (!buffer || (buffer->GetUsage() != RHI::BufferUsage::Vertex && buffer->GetUsage() != RHI::BufferUsage::Index))
			throw std::invalid_argument("Expected a vertex or index buffer");
		auto& resources = m_Graph.m_Plan.Resources;
		RGResourceHandle handle;
		for (const auto& node : resources)
		{
			if (node.ExternalBuffer == buffer.get())
			{
				handle = node.Handle;
				break;
			}
		}
		if (!handle.IsValid())
			handle = m_Graph.ImportResource("SceneGeometry" + std::to_string(resources.size()), buffer, RHI::ExternalState::HostReady());
		else if (!m_Graph.m_Imports.contains(handle.ID))
		{
			m_Graph.m_Imports.emplace(handle.ID, RenderGraph::PersistentImport{buffer->History(), RHI::ExternalState::HostReady()});
			m_Graph.Retain(buffer);
		}
		const auto state = buffer->GetUsage() == RHI::BufferUsage::Vertex ? RHI::ResourceState::VertexAndConstantBuffer : RHI::ResourceState::IndexBuffer;
		Use(handle, RGStage::VertexInput, RGAccess::Read, state);
	}

	void RenderGraphBuilder::Use(RGResourceHandle handle, RGStage stages, RGAccess access, RHI::ResourceState state)
	{
		const auto type = m_Graph.GetResourceNode(handle).Type;
		if (type == RGResourceType::Texture || type == RGResourceType::ImportedTexture)
		{
			auto usage = RHI::TextureUsage::Sampled;
			if (state == RHI::ResourceState::CopySource)
				usage = RHI::TextureUsage::TransferSource;
			else if (state == RHI::ResourceState::CopyDest)
				usage = RHI::TextureUsage::TransferDestination;
			else if (state == RHI::ResourceState::UnorderedAccess)
				usage = RHI::TextureUsage::Storage;
			m_Graph.AddTextureUsage(handle, usage);
		}
		m_PassNode.ExplicitUses.push_back({handle, stages, access, state});
		if (access == RGAccess::Read || access == RGAccess::ReadWrite)
			m_PassNode.Reads.push_back(handle);
		if (access == RGAccess::Write || access == RGAccess::ReadWrite)
			m_PassNode.BufferWrites.push_back(handle);
	}

	auto RenderGraphBuilder::Write(RGResourceHandle handle) -> RGResourceHandle
	{
		if (!handle.IsValid())
			throw std::out_of_range("RenderGraphBuilder::Write received an invalid handle");

		const auto& node = m_Graph.GetResourceNode(handle);
		if (node.Type == RGResourceType::Buffer || node.Type == RGResourceType::ImportedBuffer)
		{
			m_PassNode.BufferWrites.push_back(handle);
			return handle;
		}
		else
		{
			RGAttachmentInfo info;
			info.Handle = handle;
			return Write(info);
		}
	}

	auto RenderGraphBuilder::WriteNewVersion(RGResourceHandle source, const std::string& name) -> RGResourceHandle
	{
		auto desc = m_Graph.GetTextureDesc(source);
		desc.InitialState = RHI::ResourceState::Undefined;
		desc.Usage = RHI::TextureUsage::None;
		desc.DebugName = "Transient version";
		return Write(CreateTexture(name, desc));
	}

	auto RenderGraphBuilder::Write(const RGAttachmentInfo& info) -> RGResourceHandle
	{
		if (!info.Handle.IsValid())
			throw std::out_of_range("RenderGraphBuilder::Write received an invalid attachment handle");

		const auto& desc = m_Graph.GetTextureDesc(info.Handle);
		if (info.ResolveOnly || (m_Samples && m_Samples != desc.Samples))
			throw std::invalid_argument("Invalid attachment or inconsistent sample counts");
		if (info.Resolve.IsValid())
		{
			const auto& target = m_Graph.GetTextureDesc(info.Resolve);
			if (desc.Samples <= 1 || target.Samples != 1 || !RHI::IsBlendable(desc.PixelFormat) || desc.PixelFormat != target.PixelFormat || desc.Width != target.Width || desc.Height != target.Height)
				throw std::invalid_argument("Resolve requires a matching single-sample color texture");
		}
		m_Samples = desc.Samples;
		m_PassNode.Writes.push_back(info);
		if (info.Resolve.IsValid())
		{
			RGAttachmentInfo resolve;
			resolve.Handle = info.Resolve;
			resolve.ResolveOnly = true;
			m_PassNode.Writes.push_back(resolve);
			m_Graph.AddTextureUsage(info.Resolve, RHI::TextureUsage::ColorAttachment);
		}

		if (RHI::IsDepthFormat(desc.PixelFormat))
		{
			m_Graph.AddTextureUsage(info.Handle, RHI::TextureUsage::DepthStencilAttachment);
			m_CurrentDepthFormat = desc.PixelFormat;
		}
		else
		{
			m_Graph.AddTextureUsage(info.Handle, RHI::TextureUsage::ColorAttachment);
			m_CurrentColorFormats.push_back(desc.PixelFormat);
		}

		return info.Handle;
	}

	void RenderGraphBuilder::SetSideEffect()
	{
		m_PassNode.HasSideEffects = true;
	}

	auto RenderGraphBuilder::CreateTexture(const std::string& name, const RHI::TextureDesc& desc) -> RGResourceHandle
	{
		// Delegate the actual allocation logic to the main graph
		return m_Graph.CreateResource(name, desc);
	}

	auto RenderGraphBuilder::CreateBuffer(const std::string& name, const RHI::BufferDesc& desc) -> RGResourceHandle
	{
		return m_Graph.CreateResource(name, desc);
	}

	auto RenderGraphBuilder::LoadShader(const std::string& path, RHI::ShaderStage stage) -> RHI::IShader*
	{
		return LoadShader(ResolveShader(path), stage);
	}

	auto RenderGraphBuilder::ResolveShader(const std::string& path) -> AssetHandle
	{
		return AssetManager::Get().GetAsset(AssetType::Shader, path);
	}

	auto RenderGraphBuilder::LoadShader(AssetHandle handle, RHI::ShaderStage stage, RHI::MaterialMode mode) -> RHI::IShader*
	{
		auto shader = ShaderLibrary::AcquireShader(handle, stage, mode);
		if (shader)
			m_Graph.m_FrameResources.push_back(shader);
		return shader.get();
	}

	auto RenderGraphBuilder::CreatePipeline(RHI::PipelineDesc& desc) -> RHI::IPipeline*
	{
		// If shader assets are not loaded yet, we can't create the pipeline.
		if (desc.VertexShader == nullptr)
		{
			return nullptr;
		}

		desc.Samples = m_Samples ? m_Samples : 1;
		desc.ColorAttachmentFormats = m_CurrentColorFormats;
		desc.DepthAttachmentFormat = m_CurrentDepthFormat;

		if (desc.ColorAttachmentFormats.empty() && desc.DepthAttachmentFormat == RHI::Format::Undefined)
		{
			OPAL_WARN("Core/RenderGraph", "Creating a pipeline with no output attachments defined in this pass!");
		}

		auto pipeline = PipelineCache::AcquirePipeline(desc);
		if (pipeline)
			m_Graph.m_FrameResources.push_back(pipeline);
		return pipeline.get();
	}
} // namespace Mixture
