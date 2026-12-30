#include "mxpch.hpp"
#include <algorithm>
#include <stdexcept>
#include "Platform/Vulkan/Command/List.hpp"
#include "Mixture/Render/RenderStats.hpp"

#include "Platform/Vulkan/Descriptors/Allocator.hpp"
#include "Platform/Vulkan/Queue.hpp"
#include "Platform/Vulkan/Context.hpp"
#include "Platform/Vulkan/Resources/Texture.hpp"
#include "Platform/Vulkan/Resources/Buffer.hpp"
#include "Platform/Vulkan/Descriptors/Builder.hpp"

#include <set>
#include "Platform/Vulkan/Pipeline/ComputePipeline.hpp"
#include "Platform/Vulkan/Pipeline/Pipeline.hpp"
#include "Platform/Vulkan/ResourcePolicy.hpp"

namespace Mixture::Vulkan
{
	namespace
	{
		namespace Utils
		{
			void InsertImageBarrier(vk::CommandBuffer cmdbuffer, vk::Image image,
									vk::ImageLayout oldLayout, vk::ImageLayout newLayout,
									vk::PipelineStageFlags srcStage, vk::PipelineStageFlags dstStage,
									vk::AccessFlags srcAccess, vk::AccessFlags dstAccess)
			{
				vk::ImageMemoryBarrier barrier;
				barrier.oldLayout = oldLayout;
				barrier.newLayout = newLayout;
				barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.image = image;
				barrier.subresourceRange.aspectMask = vk::ImageAspectFlagBits::eColor;
				barrier.subresourceRange.baseMipLevel = 0;
				barrier.subresourceRange.levelCount = 1;
				barrier.subresourceRange.baseArrayLayer = 0;
				barrier.subresourceRange.layerCount = 1;
				barrier.srcAccessMask = srcAccess;
				barrier.dstAccessMask = dstAccess;

				cmdbuffer.pipelineBarrier(
					srcStage, dstStage,
					vk::DependencyFlags(),
					0, nullptr, 0, nullptr,
					1, &barrier);
			}
		} // namespace Utils
	} // namespace

    void CommandList::InvalidateGraphicsState()
    {
        RequireRecording();
        m_Viewport.reset();
        m_Scissor.reset();
        m_VertexBuffers.fill(nullptr);
        m_IndexBuffer = nullptr;
        m_IsPipelineBound = false;
        m_CurrentPipeline = nullptr;
        m_CurrentPipelineLayout = nullptr;
        m_Bindings.clear();
        m_MaterialSets.clear();
        m_MaterialSet = nullptr;
        m_DescriptorsDirty = false;
        m_Compute = nullptr;
        m_Storage.clear();
    }

    void CommandList::AppendWorkers(std::span<const vk::CommandBuffer> buffers)
    {
        RequireRecording();
        if (m_Rendering)
            throw std::logic_error("Parallel recording requires complete rendering scopes");
        m_CommandContext.graphicsCommandBuffer.executeCommands(static_cast<uint32_t>(buffers.size()), buffers.data());
        // Vulkan leaves primary binding state undefined after secondary execution.
        InvalidateGraphicsState();
    }

    void CommandList::Begin()
    {
        BeginRecording();
        InvalidateGraphicsState();
		if (m_CommandContext.Activity)
			m_CommandContext.Activity->Graphics = true;

		vk::CommandBufferBeginInfo beginInfo;
		beginInfo.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit; // Reset every frame
        vk::CommandBufferInheritanceInfo inheritance;
        if (m_CommandContext.WorkerDescriptors)
            beginInfo.pInheritanceInfo = &inheritance;
        if (!m_CommandContext.PhysicalQueue)
        {
            m_CommandContext.transferCommandBuffer.begin(beginInfo);
            Context::Get().BeginTransferUploads(m_CommandContext.transferCommandBuffer);
            m_CommandContext.computeCommandBuffer.begin(beginInfo);
        }
		m_CommandContext.graphicsCommandBuffer.begin(beginInfo);

        if (m_SwapchainImage && m_CommandContext.BeginDrawable)
        {
            Stats().RecordBarrier();
            Utils::InsertImageBarrier(
                m_CommandContext.graphicsCommandBuffer, m_SwapchainImage,
                vk::ImageLayout::eUndefined,
                vk::ImageLayout::eColorAttachmentOptimal,
                // Chain the layout transition to the image-available wait at color output.
                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                vk::AccessFlags(),
                vk::AccessFlagBits::eColorAttachmentWrite);
        }
	}

	void CommandList::End()
    {
        RequireRecording();
        if (m_Rendering)
            throw std::logic_error("EndRendering required before End");
        if (m_SwapchainImage && m_CommandContext.EndDrawable)
        {
            Stats().RecordBarrier();
            Utils::InsertImageBarrier(
                m_CommandContext.graphicsCommandBuffer, m_SwapchainImage,
                vk::ImageLayout::eColorAttachmentOptimal,
                vk::ImageLayout::ePresentSrcKHR,
                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                vk::PipelineStageFlagBits::eBottomOfPipe,
                vk::AccessFlagBits::eColorAttachmentWrite,
                vk::AccessFlags() // Presentation reads implicitly
            );
        }

        if (!m_CommandContext.PhysicalQueue)
        {
            Context::Get().EndTransferUploads();
            m_CommandContext.transferCommandBuffer.end();
            m_CommandContext.computeCommandBuffer.end();
        }
		m_CommandContext.graphicsCommandBuffer.end();
        FinishRecording();
	}

	void CommandList::BeginRendering(const RHI::RenderingInfo& info)
    {
        RequireRecording();
        if (m_CommandContext.PhysicalQueue && *m_CommandContext.PhysicalQueue != Context::Get().Queues().Graphics)
            throw std::logic_error("Graphics rendering requires a graphics batch");
        if (!RHI::ValidAttachments(info))
			throw std::invalid_argument("Invalid depth, sample count or color resolve attachment");
		if (info.ColorAttachments.empty())
		{
			OPAL_WARN("Core/Vulkan", "BeginRendering called with NO Color Attachments!");
		}

		Vector<vk::RenderingAttachmentInfo> vkColorAttachments;
		vkColorAttachments.reserve(info.ColorAttachments.size());

		for (const auto& attachment : info.ColorAttachments)
		{
			if (!attachment.Image)
				continue;

			// Cast abstract ITexture to concrete VulkanTexture to get the view
			// NOTE: Ensure your Vulkan::Texture class has GetImageView()
			auto* vulkanTexture = static_cast<Texture*>(attachment.Image);

			vk::RenderingAttachmentInfo vkInfo;
			vkInfo.imageView = vulkanTexture->GetImageView();
			if (attachment.Resolve)
			{
				vkInfo.resolveMode = vk::ResolveModeFlagBits::eAverage;
				vkInfo.resolveImageView = static_cast<Texture*>(attachment.Resolve)->GetImageView();
				vkInfo.resolveImageLayout = vk::ImageLayout::eColorAttachmentOptimal;
			}
			vkInfo.imageLayout = vk::ImageLayout::eColorAttachmentOptimal; // Or infer from texture usage

			// Operations
			vkInfo.loadOp = EnumMapper::MapLoadOp(attachment.LoadOp);
			vkInfo.storeOp = EnumMapper::MapStoreOp(attachment.StoreOp);

			// Clear Color (R, G, B, A)
			vkInfo.clearValue.color = std::array<float, 4>{
				attachment.ClearColor[0],
				attachment.ClearColor[1],
				attachment.ClearColor[2],
				attachment.ClearColor[3]};

			vkColorAttachments.push_back(vkInfo);
		}

		vk::RenderingAttachmentInfo vkDepthAttachment;
		bool hasDepth = (info.DepthAttachment != nullptr && info.DepthAttachment->Image != nullptr);

		if (hasDepth)
		{
			const auto& attachment = *info.DepthAttachment;
			auto* vulkanTexture = static_cast<Texture*>(attachment.Image);

			vkDepthAttachment.imageView = vulkanTexture->GetImageView();
			vkDepthAttachment.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;

			vkDepthAttachment.loadOp = EnumMapper::MapLoadOp(attachment.LoadOp);
			vkDepthAttachment.storeOp = EnumMapper::MapStoreOp(attachment.StoreOp);

			// Depth Clear Value (Depth, Stencil)
			vkDepthAttachment.clearValue.depthStencil = vk::ClearDepthStencilValue(attachment.DepthClearValue, attachment.StencilClearValue);
		}

		vk::RenderingInfo vkInfo;

		// Render Area
		vkInfo.renderArea = vk::Rect2D(
			{static_cast<int32_t>(info.RenderAreaX), static_cast<int32_t>(info.RenderAreaY)},
			{info.RenderAreaWidth, info.RenderAreaHeight});

		vkInfo.layerCount = 1;

		// Link Color
		if (!vkColorAttachments.empty())
		{
			vkInfo.colorAttachmentCount = static_cast<uint32_t>(vkColorAttachments.size());
			vkInfo.pColorAttachments = vkColorAttachments.data();
		}

		// Link Depth
		if (hasDepth)
		{
			vkInfo.pDepthAttachment = &vkDepthAttachment;

			if (RHI::HasStencil(info.DepthAttachment->Image->GetFormat()))
				vkInfo.pStencilAttachment = &vkDepthAttachment;
		}

		m_CommandContext.graphicsCommandBuffer.beginRendering(vkInfo);
        m_Rendering = true;
	}

	void CommandList::EndRendering()
    {
        RequireRecording();
		m_CommandContext.graphicsCommandBuffer.endRendering();
        m_Rendering = false;
        // A new rendering scope must emit all dynamic and pipeline commands.
        m_Viewport.reset();
        m_Scissor.reset();
        m_VertexBuffers.fill(nullptr);
        m_IndexBuffer = nullptr;
        m_IsPipelineBound = false;
        m_MaterialSet = nullptr;
        m_DescriptorsDirty = !m_Bindings.empty();
	}

	void CommandList::SetViewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        RequireRecording();
		// Vulkan Y-flip standard: negative height, y = y + height
		vk::Viewport viewport(x, y + height, width, -height, minDepth, maxDepth);
        if (m_Viewport == viewport)
            return;
        m_Viewport = viewport;
        Stats().RecordStateCall();
        m_CommandContext.graphicsCommandBuffer.setViewport(0, 1, &viewport);
	}

	void CommandList::SetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        RequireRecording();
		vk::Rect2D scissor({x, y}, {width, height});
        if (m_Scissor == scissor)
            return;
        m_Scissor = scissor;
        Stats().RecordStateCall();
        m_CommandContext.graphicsCommandBuffer.setScissor(0, 1, &scissor);
	}

    void CommandList::BindComputePipeline(RHI::IPipeline& pipeline)
    {
        RequireRecording();
        auto& context = Context::Get();
        auto* compute = dynamic_cast<ComputePipeline*>(&pipeline);
        if (m_Rendering || !compute || !compute->IsValid() || compute->Owner.get() != &context.GetLogicalDevice() ||
            !context.SupportsCompute(m_CommandContext.PhysicalQueue.value_or(context.Queues().Graphics)))
            throw std::invalid_argument("Invalid compute pipeline, queue or rendering scope");
        m_Compute = compute;
        m_Storage.clear();
        m_CommandContext.graphicsCommandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, *compute->Handle);
    }

    void CommandList::SetStorageBuffer(uint32_t binding, RHI::IBuffer& resource)
    {
        RequireRecording();
        auto* buffer = dynamic_cast<Buffer*>(&resource);
        if (!m_Compute || !buffer || &buffer->Owner() != m_Compute->Owner.get() ||
            resource.GetUsage() != RHI::BufferUsage::Storage ||
            resource.GetSize() > m_Compute->Owner->GetPhysicalDevice().GetProperties().limits.maxStorageBufferRange)
            throw std::invalid_argument("Invalid Vulkan compute storage buffer or range");
        m_Storage[binding] = buffer;
    }

    void CommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
    {
        RequireRecording();
        ValidateDispatch(m_Compute, m_Storage, x, y, z);
        const auto limits = m_Compute->Owner->GetPhysicalDevice().GetProperties().limits;
        if (m_Rendering || x > limits.maxComputeWorkGroupCount[0] || y > limits.maxComputeWorkGroupCount[1] ||
            z > limits.maxComputeWorkGroupCount[2])
            throw std::invalid_argument("Vulkan dispatch exceeds limits or is inside rendering");

        auto command = m_CommandContext.graphicsCommandBuffer;
        if (!m_Storage.empty())
        {
            vk::DescriptorSet set;
            if (!Descriptors()->Allocate(*m_Compute->Set, set))
                throw std::runtime_error("Failed to allocate compute descriptors");
            Stats().RecordDescriptorAllocation();
            Vector<vk::DescriptorBufferInfo> descriptors;
            Vector<vk::WriteDescriptorSet> writes;
            descriptors.reserve(m_Storage.size());
            for (const auto& [binding, resource] : m_Storage)
            {
                auto& info = descriptors.emplace_back(static_cast<Buffer*>(resource)->GetHandle(), 0, resource->GetSize());
                writes.emplace_back(set, binding, 0, 1, vk::DescriptorType::eStorageBuffer, nullptr, &info);
            }
            m_Compute->Owner->GetHandle().updateDescriptorSets(writes, {});
            command.bindDescriptorSets(vk::PipelineBindPoint::eCompute, *m_Compute->Layout, 0, set, {});
        }
        command.dispatch(x, y, z);
    }

    void CommandList::CopyBuffer(RHI::IBuffer& source, RHI::IBuffer& destination, size_t bytes)
    {
        RequireRecording();
        ValidateCopy(source, destination, bytes);
        auto* from = dynamic_cast<Buffer*>(&source);
        auto* to = dynamic_cast<Buffer*>(&destination);
        if (m_Rendering || !from || !to || &from->Owner() != &to->Owner() || &from->Owner() != &Context::Get().GetLogicalDevice())
            throw std::invalid_argument("Invalid Vulkan copy device or rendering scope");
        auto command = m_CommandContext.graphicsCommandBuffer;
        command.copyBuffer(from->GetHandle(), to->GetHandle(), vk::BufferCopy(0, 0, bytes));
        if (destination.GetUsage() == RHI::BufferUsage::TransferDst)
        {
            vk::BufferMemoryBarrier host(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eHostRead,
                                         VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, to->GetHandle(), 0, bytes);
            command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost, {}, {}, host, {});
            Stats().RecordBarrier();
        }
    }

    void CommandList::Barriers(std::span<const RHI::Barrier> barriers)
    {
        RequireRecording();
        if (barriers.empty())
            return;
        if (m_Rendering)
            throw std::logic_error("Batch barriers must be outside rendering");
        Vector<vk::BufferMemoryBarrier> buffers;
        Vector<vk::ImageMemoryBarrier> images;
        vk::PipelineStageFlags sources, destinations;
        auto& context = Context::Get();
        for (const auto& barrier : barriers)
        {
            const bool transfer = barrier.SourceQueue != barrier.DestinationQueue;
            const bool acquire = transfer && !barrier.Release;
            const auto before = MapResourceState(barrier.Before);
            const auto after = MapResourceState(barrier.After);
            const auto from = transfer ? context.PhysicalQueue(barrier.SourceQueue).GetFamilyIndex() : VK_QUEUE_FAMILY_IGNORED;
            const auto to = transfer ? context.PhysicalQueue(barrier.DestinationQueue).GetFamilyIndex() : VK_QUEUE_FAMILY_IGNORED;
            const auto srcFamily = from != to ? from : VK_QUEUE_FAMILY_IGNORED;
            const auto dstFamily = from != to ? to : VK_QUEUE_FAMILY_IGNORED;
            // A semaphore orders separate queues in one family. Transition the
            // layout once, on the consumer, without an ownership operation.
            if (barrier.Release && from == to)
                continue;
            const bool initial = barrier.SourceStages == RGStage::None;
            sources |= acquire || initial ? vk::PipelineStageFlagBits::eTopOfPipe : BatchStages(barrier.SourceStages);
            destinations |= barrier.Release ? vk::PipelineStageFlagBits::eBottomOfPipe : BatchStages(barrier.DestinationStages);
            auto access = [](ResourceStateMapping mapping, RHI::ResourceState state, RGStage stages)
            {
                if (state == RHI::ResourceState::VertexAndConstantBuffer)
                    return vk::AccessFlags(stages == RGStage::VertexInput ? vk::AccessFlagBits::eVertexAttributeRead : vk::AccessFlagBits::eUniformRead);
                return mapping.Access;
            };
            const auto srcAccess = (acquire || initial) ? vk::AccessFlags{} : access(before, barrier.Before, barrier.SourceStages);
            const auto dstAccess = barrier.Release ? vk::AccessFlags{} : access(after, barrier.After, barrier.DestinationStages);
            // A same-state write still needs visibility. Never elide it based on layout alone.
            if (auto* buffer = dynamic_cast<Buffer*>(barrier.Buffer))
                buffers.emplace_back(srcAccess, dstAccess, srcFamily, dstFamily, buffer->GetHandle(), barrier.Offset, barrier.Count);
            else if (auto* texture = dynamic_cast<Texture*>(barrier.Texture))
                images.emplace_back(srcAccess, dstAccess, before.Layout, after.Layout, srcFamily, dstFamily, texture->GetImage(),
                                    vk::ImageSubresourceRange(GetImageAspect(texture->GetFormat()), 0, 1, 0, 1));
            else
                throw std::invalid_argument("Missing Vulkan batch barrier resource");
        }
        if (buffers.empty() && images.empty())
            return;
        Stats().RecordBarrier();
        if (std::ranges::any_of(barriers, [](const auto& barrier) { return barrier.ActivateColorAlias; }))
        {
            // An image barrier cannot make another image's writes available.
            // Finish those writes before the new image's layout transition.
            vk::MemoryBarrier alias(vk::AccessFlagBits::eColorAttachmentWrite,
                                    vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite);
            m_CommandContext.graphicsCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                vk::PipelineStageFlagBits::eAllCommands, {}, alias, {}, {});
            Stats().RecordBarrier();
            sources |= vk::PipelineStageFlagBits::eAllCommands;
        }
        m_CommandContext.graphicsCommandBuffer.pipelineBarrier(sources, destinations, {}, {}, buffers, images);
    }

	void CommandList::BindPipeline(RHI::IPipeline* pipeline)
    {
        RequireRecording();
		if (!pipeline)
		{
			m_IsPipelineBound = false;
			m_CurrentPipeline = nullptr;
			return;
		}

        if (m_IsPipelineBound && m_CurrentPipeline == pipeline)
            return;
        auto* vkPipeline = dynamic_cast<Pipeline*>(pipeline);
        if (!vkPipeline)
            throw std::invalid_argument("Expected a Vulkan graphics pipeline");
        m_IsPipelineBound = true;
		if (m_CurrentPipeline != vkPipeline)
        {
            // Preserve compatible prebindings, never replay an old set into a smaller layout.
            std::erase_if(m_Bindings, [&](const auto& entry)
            {
                const auto [set, binding] = entry.first;
                return !vkPipeline->AcceptsDescriptor(set, binding, entry.second.Type);
            });
            m_DescriptorsDirty = !m_Bindings.empty();
            m_MaterialSet = nullptr;
        }
		m_CurrentPipeline = vkPipeline;
		m_CurrentPipelineLayout = vkPipeline->GetLayout();
        Stats().RecordStateCall();
        m_CommandContext.graphicsCommandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, vkPipeline->GetHandle());
	}

	void CommandList::BindVertexBuffer(RHI::IBuffer* buffer, uint32_t binding)
    {
        RequireRecording();
		// Safety check (or assert) that usage is correct
		if (!buffer || binding >= 11 || buffer->GetUsage() != RHI::BufferUsage::Vertex)
		{
			OPAL_ERROR("Core/Vulkan", "Trying to bind non-vertex buffer as vertex buffer!");
			return;
		}

		auto vkBuffer = static_cast<Buffer*>(buffer);

        if (m_VertexBuffers[binding] == vkBuffer->GetHandle())
            return;
        m_VertexBuffers[binding] = vkBuffer->GetHandle();
        Stats().RecordStateCall();
		const vk::Buffer handle = vkBuffer->GetHandle();
		constexpr vk::DeviceSize offset = 0;

		m_CommandContext.graphicsCommandBuffer.bindVertexBuffers(binding, 1, &handle, &offset);
	}

	void CommandList::BindIndexBuffer(RHI::IBuffer* buffer)
    {
        RequireRecording();
        if (!buffer || buffer->GetUsage() != RHI::BufferUsage::Index)
		{
			OPAL_ERROR("Core/Vulkan", "Trying to bind non-index buffer as index buffer!");
			return;
		}

		auto vkBuffer = static_cast<Buffer*>(buffer);

        if (m_IndexBuffer == vkBuffer->GetHandle())
            return;
        m_IndexBuffer = vkBuffer->GetHandle();
        Stats().RecordStateCall();
        // Default to 32-bit indices for simplicity
		m_CommandContext.graphicsCommandBuffer.bindIndexBuffer(vkBuffer->GetHandle(), 0, vk::IndexType::eUint32);
	}

	void CommandList::PipelineBarrier(RHI::ITexture* texture, RHI::ResourceState oldState, RHI::ResourceState newState)
    {
        RequireRecording();
		if (!texture || oldState == newState)
			return;
		const auto before = MapResourceState(oldState);
		const auto after = MapResourceState(newState);
		auto* vulkanTexture = static_cast<Texture*>(texture);

		vk::ImageMemoryBarrier barrier;
		barrier.srcAccessMask = before.Access;
		barrier.dstAccessMask = after.Access;
		barrier.oldLayout = before.Layout;
		barrier.newLayout = after.Layout;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = vulkanTexture->GetImage();
		barrier.subresourceRange = vk::ImageSubresourceRange(
			GetImageAspect(texture->GetFormat()), 0, 1, 0, 1);

		Stats().RecordBarrier();
        m_CommandContext.graphicsCommandBuffer.pipelineBarrier(
			before.Stages, after.Stages, {}, {}, {}, barrier);
	}

	void CommandList::PipelineBarrier(RHI::IBuffer* buffer, RHI::ResourceState oldState, RHI::ResourceState newState)
    {
        RequireRecording();
		if (!buffer || oldState == newState)
			return;
		const auto before = MapResourceState(oldState);
		const auto after = MapResourceState(newState);
		auto* vulkanBuffer = static_cast<Buffer*>(buffer);

		vk::BufferMemoryBarrier barrier;
		barrier.srcAccessMask = before.Access;
		barrier.dstAccessMask = after.Access;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.buffer = vulkanBuffer->GetHandle();
		barrier.offset = 0;
		barrier.size = VK_WHOLE_SIZE;
		Stats().RecordBarrier();
        m_CommandContext.graphicsCommandBuffer.pipelineBarrier(
			before.Stages, after.Stages, {}, {}, barrier, {});
	}

	void CommandList::PushConstants(RHI::IPipeline* pipeline, RHI::ShaderStage stage, const void* data, uint32_t size)
    {
        RequireRecording();
		if (!pipeline || !data || size == 0)
			return;
		auto* vulkanPipeline = dynamic_cast<Pipeline*>(pipeline);
        if (!vulkanPipeline)
            throw std::invalid_argument("Expected a Vulkan graphics pipeline");
		const vk::ShaderStageFlags stages = EnumMapper::MapShaderStage(stage);
		const auto* range = vulkanPipeline->FindPushConstantRange(stages, size);
		if (!range)
		{
			OPAL_ERROR("Core/Vulkan", "Push constant write is not covered by the pipeline layout");
			return;
		}
		m_CommandContext.graphicsCommandBuffer.pushConstants(
			vulkanPipeline->GetLayout(), range->stageFlags, range->offset, size, data);
	}

	void CommandList::SetUniformBuffer(uint32_t binding, RHI::IBuffer* buffer, uint32_t set)
    {
        RequireRecording();
        if (m_CurrentPipeline && m_CurrentPipeline->Material().ReservesSet(set))
            throw std::invalid_argument("Set 3 is reserved for BindMaterial on this pipeline");
        auto& state = m_Bindings[{set, binding}];
        if (state.Type == vk::DescriptorType::eUniformBuffer && state.Buffer == buffer)
            return;
        state = {buffer, nullptr, vk::DescriptorType::eUniformBuffer};
        m_DescriptorsDirty = true;
	}

	void CommandList::BindMaterial(const RHI::MaterialSnapshot& material)
    {
        RequireRecording();
        if (!m_Rendering || !m_IsPipelineBound || !m_CurrentPipeline || !material)
            throw std::logic_error("Material binding requires a render pass, pipeline and pinned textures");
        const auto mode = m_CurrentPipeline->Material().Mode;
        if (mode == RHI::MaterialMode::None || material.Mode(mode == RHI::MaterialMode::Indexed) != mode)
            throw std::invalid_argument("Material does not match the Vulkan shader variant");

        const auto key = std::make_tuple(m_CurrentPipeline, material.Retain(),
                                         mode == RHI::MaterialMode::Indexed ? 0u : material.Index());
        auto found = m_MaterialSets.find(key);
        if (found == m_MaterialSets.end())
        {
            const uint32_t count = mode == RHI::MaterialMode::Indexed ? RHI::MaterialPageSize : 1;
            auto* allocator = Descriptors();
            const auto layout = m_CurrentPipeline->GetDescriptorSetLayout(3);
            std::array<vk::DescriptorImageInfo, RHI::MaterialPageSize> images;
            for (uint32_t i = 0; i < count; ++i)
            {
                // Vulkan requires every element of the bounded array to be initialized.
                auto* image = count > 1 && i < material.Images().size() ? material.Images()[i].get() : material.Selected();
                auto* texture = dynamic_cast<Texture*>(image);
                if (!texture || !texture->CanSample(*allocator->GetDevice()))
                    throw std::invalid_argument("Material needs a sampled texture from the Vulkan device");
                images[i] = texture->GetDescriptorInfo();
            }
            vk::DescriptorSet set;
            if (!layout || !allocator->Allocate(layout, set))
                throw std::runtime_error("Cannot allocate Vulkan material descriptors");
            Stats().RecordDescriptorAllocation();
            const std::array writes{
                vk::WriteDescriptorSet(set, 0, 0, count, vk::DescriptorType::eSampledImage, images.data()),
                vk::WriteDescriptorSet(set, 1, 0, count, vk::DescriptorType::eSampler, images.data())};
            allocator->GetDevice()->GetHandle().updateDescriptorSets(writes, {});
            found = m_MaterialSets.emplace(key, set).first;
        }
        if (m_MaterialSet != found->second)
        {
            m_MaterialSet = found->second;
            Stats().RecordStateCall();
            m_CommandContext.graphicsCommandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, m_CurrentPipelineLayout, 3, 1, &m_MaterialSet, 0, nullptr);
        }
    }

    void CommandList::SetTexture(uint32_t binding, RHI::ITexture* texture, uint32_t set)
    {
        RequireRecording();
        if (m_CurrentPipeline && m_CurrentPipeline->Material().ReservesSet(set))
            throw std::invalid_argument("Set 3 is reserved for BindMaterial on this pipeline");
        auto& state = m_Bindings[{set, binding}];
        if (state.Type == vk::DescriptorType::eCombinedImageSampler && state.Texture == texture)
            return;
        state = {nullptr, texture, vk::DescriptorType::eCombinedImageSampler};
        m_DescriptorsDirty = true;
	}

	void CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
    {
        RequireRecording();
        if (!m_Rendering || !m_IsPipelineBound)
            throw std::logic_error("Vulkan draw requires active rendering and a bound graphics pipeline");
        if (!FlushDescriptors())
			return;

		Stats().RecordDraw(vertexCount, instanceCount);

		m_CommandContext.graphicsCommandBuffer.draw(vertexCount, instanceCount, firstVertex, firstInstance);
	}

	void CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance)
    {
        RequireRecording();
        if (!m_Rendering || !m_IsPipelineBound)
            throw std::logic_error("Vulkan draw requires active rendering and a bound graphics pipeline");
        if (!FlushDescriptors())
			return;

        if (!m_IndexBuffer)
            throw std::logic_error("Vulkan indexed draw requires an index buffer");
        Stats().RecordDrawIndexed(indexCount, instanceCount);

		m_CommandContext.graphicsCommandBuffer.drawIndexed(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
	}

    DescriptorAllocator* CommandList::Descriptors() const
    {
        return m_CommandContext.WorkerDescriptors ? m_CommandContext.WorkerDescriptors
                                                  : Context::Get().GetCurrentDescriptorAllocator();
    }

    auto CommandList::FlushDescriptors() -> bool
	{
		if (m_CurrentPipeline->Material().Mode != RHI::MaterialMode::None && !m_MaterialSet)
            throw std::logic_error("Missing Vulkan material binding");
        if (!m_DescriptorsDirty)
            return true;

		auto& context = Context::Get();

		auto* allocator = Descriptors();
		auto* cache = context.GetDescriptorLayoutCache();

		std::set<uint32_t> usedSets;
		for (const auto& [location, state] : m_Bindings)
		{
			(void)state;
			usedSets.insert(location.first);
		}

		for (const uint32_t set : usedSets)
		{
			const auto setLayout = m_CurrentPipeline->GetDescriptorSetLayout(set);
			if (!setLayout)
			{
				OPAL_ERROR("Core/Vulkan", "Skipping draw. Pipeline has no descriptor layout for set {}", set);
				return false;
			}
			auto builder = DescriptorBuilder::Begin(allocator, cache);
			for (auto& [location, state] : m_Bindings)
			{
				if (location.first != set)
					continue;
				const uint32_t binding = location.second;
                if (!m_CurrentPipeline->AcceptsDescriptor(set, binding, state.Type))
                {
                    OPAL_ERROR("Core/Vulkan", "Skipping draw. Incompatible descriptor at set {}, binding {}", set, binding);
                    return false;
                }
                if (state.Buffer)
				{
					auto* vkBuf = static_cast<Buffer*>(state.Buffer);
					vk::DescriptorBufferInfo info(vkBuf->GetHandle(), 0, vkBuf->GetSize());
					builder.BindBuffer(binding, info, state.Type,
									   vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment);
				}
				else if (state.Texture)
				{
					auto* vkTex = static_cast<Texture*>(state.Texture);
					builder.BindImage(binding, vkTex->GetDescriptorInfo(), state.Type, vk::ShaderStageFlagBits::eFragment);
				}
				else
				{
					OPAL_ERROR("Core/Vulkan", "Skipping draw. Null descriptor at set {}, binding {}", set, binding);
					return false;
				}
			}

			vk::DescriptorSet newSet;
			if (!builder.BuildWithLayout(newSet, setLayout))
			{
				OPAL_ERROR("Core/Vulkan", "Skipping draw. Failed to allocate descriptor set {}", set);
				return false;
			}
			Stats().RecordDescriptorAllocation();
            Stats().RecordStateCall();
            m_CommandContext.graphicsCommandBuffer.bindDescriptorSets(
				vk::PipelineBindPoint::eGraphics, m_CurrentPipelineLayout,
				set, 1, &newSet, 0, nullptr);
		}

		m_DescriptorsDirty = false;
		return true;
	}
} // namespace Mixture::Vulkan
