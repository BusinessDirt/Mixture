#pragma once

/**
 * @file CommandList.hpp
 * @brief Vulkan implementation of the CommandList interface.
 */

#include <optional>
#include <tuple>
#include "Platform/Vulkan/Definitions.hpp"
#include "Platform/Vulkan/FrameSubmission.hpp"
#include "Mixture/Render/RHI/ICommandList.hpp"
#include <array>

namespace Mixture::Vulkan
{
	class Pipeline;
    class DescriptorAllocator;

	struct FrameCommandContext
	{
		vk::CommandBuffer graphicsCommandBuffer;
		vk::CommandBuffer transferCommandBuffer;
		vk::CommandBuffer computeCommandBuffer;
		FrameQueueActivity* Activity = nullptr;
        std::optional<uint32_t> PhysicalQueue;
        DescriptorAllocator* WorkerDescriptors = nullptr;
        bool BeginDrawable = true;
        bool EndDrawable = true;
	};

	/**
	 * @brief Vulkan implementation of the CommandList.
	 *
	 * Records commands into a Vulkan Command Buffer.
	 */
	class CommandList : public RHI::ICommandList
	{
	public:
		/**
		 * @brief Constructs a Vulkan CommandList.
		 *
		 * @param commandContext The context containing the Vulkan command buffers.
		 * @param swapchainImage The swapchain image for the current frame.
		 */
		CommandList(const FrameCommandContext& commandContext, vk::Image swapchainImage)
			: m_CommandContext(commandContext), m_SwapchainImage(swapchainImage) {}

		~CommandList() = default;

		void Begin() override;
        void InvalidateGraphicsState() override;
		void End() override;

		void BeginRendering(const RHI::RenderingInfo& info) override;
		void EndRendering() override;

		void SetViewport(float x, float y, float width, float height, float minDepth = 0.0f, float maxDepth = 1.0f) override;
		void SetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) override;

        void BindComputePipeline(RHI::IPipeline& pipeline) override;
        void SetStorageBuffer(uint32_t binding, RHI::IBuffer& buffer) override;
        void Dispatch(uint32_t x, uint32_t y, uint32_t z) override;
        void CopyBuffer(RHI::IBuffer& source, RHI::IBuffer& destination, size_t bytes) override;
        void Barriers(std::span<const RHI::Barrier> barriers) override;
		void BindPipeline(RHI::IPipeline* pipeline) override;
		void BindVertexBuffer(RHI::IBuffer* buffer, uint32_t binding = 0) override;
		void BindIndexBuffer(RHI::IBuffer* buffer) override;

		void PipelineBarrier(RHI::ITexture* texture, RHI::ResourceState oldState, RHI::ResourceState newState) override;
		void PipelineBarrier(RHI::IBuffer* buffer, RHI::ResourceState oldState, RHI::ResourceState newState) override;
		void PushConstants(RHI::IPipeline* pipeline, RHI::ShaderStage stage, const void* data, uint32_t size) override;
		void SetUniformBuffer(uint32_t binding, RHI::IBuffer* buffer, uint32_t set = 0) override;
		void BindMaterial(const RHI::MaterialSnapshot& material) override;
        void SetTexture(uint32_t binding, RHI::ITexture* texture, uint32_t set = 0) override;

		void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override;
		void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) override;

		void MarkTransferWork()
        {
            RequireRecording();
			if (m_CommandContext.Activity)
				m_CommandContext.Activity->Transfer = true;
		}

		void MarkComputeWork()
        {
            RequireRecording();
			if (m_CommandContext.Activity)
				m_CommandContext.Activity->Compute = true;
		}

		vk::CommandBuffer GetGraphicsCommandBuffer() const
        {
            RequireRecording();
			return m_CommandContext.graphicsCommandBuffer;
		}

    private:
        class ComputePipeline* m_Compute = nullptr;
        std::map<uint32_t, RHI::IBuffer*> m_Storage;
	private:
		/** Failed sets stay dirty. Callers must skip the draw until every set binds. */
		bool FlushDescriptors();
        DescriptorAllocator* Descriptors() const;
        friend class Context;
        void AppendWorkers(std::span<const vk::CommandBuffer> buffers);
        std::optional<vk::Viewport> m_Viewport;
        std::optional<vk::Rect2D> m_Scissor;
        std::array<vk::Buffer, 11> m_VertexBuffers{};
        vk::Buffer m_IndexBuffer;

	private:
		// Staging area for bindings
		struct BindingState
		{
			RHI::IBuffer* Buffer;
			RHI::ITexture* Texture;
			vk::DescriptorType Type;
		};

		std::map<std::tuple<Pipeline*, Ref<void>, uint32_t>, vk::DescriptorSet> m_MaterialSets;
        vk::DescriptorSet m_MaterialSet;
        FrameCommandContext m_CommandContext;
		vk::Image m_SwapchainImage;
		vk::PipelineLayout m_CurrentPipelineLayout;
		Pipeline* m_CurrentPipeline = nullptr;

		std::map<std::pair<uint32_t, uint32_t>, BindingState> m_Bindings;
		bool m_DescriptorsDirty = false;
        bool m_Rendering = false;
		bool m_IsPipelineBound = false;
	};
} // namespace Mixture::Vulkan
