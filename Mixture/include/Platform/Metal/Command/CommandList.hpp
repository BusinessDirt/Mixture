#pragma once
#if defined(OPAL_PLATFORM_DARWIN)

/**
 * @file CommandList.hpp
 * @brief Metal implementation of the CommandList interface.
 */

#include "Platform/Metal/Definitions.hpp"
#include "Mixture/Render/RHI/ICommandList.hpp"
#include <array>
#include <optional>

namespace Mixture::Metal
{
	class Device;
	class Pipeline;

	/**
	 * @brief Metal implementation of a command list.
	 */
	class CommandList : public RHI::ICommandList
	{
	public:
		/** The device must outlive this standalone command list. */
        explicit CommandList(Device& device);

		// The frame owner schedules presentation and commits this buffer.
		explicit CommandList(MTL::CommandBuffer& frame) : m_CommandBuffer(&frame) {}

		~CommandList();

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

		// Graph transitions occur between encoders on one queue. Metal tracks
		// hazards for these resources. Untracked heaps or multiple queues
		// would require explicit fences or events before using this path.
		void PipelineBarrier(RHI::ITexture* texture, RHI::ResourceState oldState, RHI::ResourceState newState) override { RequireRecording(); }

		void PipelineBarrier(RHI::IBuffer* buffer, RHI::ResourceState oldState, RHI::ResourceState newState) override { RequireRecording(); }

		void PushConstants(RHI::IPipeline* pipeline, RHI::ShaderStage stage, const void* data, uint32_t size) override;
		void SetUniformBuffer(uint32_t binding, RHI::IBuffer* buffer, uint32_t set = 0) override;
		void BindMaterial(const RHI::MaterialSnapshot& material) override;
        void SetTexture(uint32_t binding, RHI::ITexture* texture, uint32_t set = 0) override;

		void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override;
		void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) override;

		MTL::CommandBuffer* GetCommandBuffer() const
        {
            RequireRecording();
			return m_CommandBuffer;
		}

		MTL::RenderCommandEncoder* GetEncoder() const
        {
            RequireRecording();
			return m_Encoder;
		}

    private:
        friend class Context;
        /** Resume the frame after a group of independent buffers. */
        void ContinueWith(MTL::CommandBuffer& next);
        class ComputePipeline* m_Compute = nullptr;
        std::map<uint32_t, RHI::IBuffer*> m_Storage;
	private:
		void DiscardRecording() noexcept override;
        std::optional<std::array<float, 6>> m_Viewport;
        std::optional<MTL::ScissorRect> m_Scissor;
        // Metal uniforms, push constants and geometry share native buffer slots.
        std::array<MTL::Buffer*, 31> m_VertexBuffers{};
        std::array<MTL::Buffer*, 31> m_FragmentBuffers{};
        std::array<MTL::Texture*, 128> m_VertexTextures{};
        std::array<MTL::Texture*, 128> m_FragmentTextures{};
        Device* m_Device = nullptr;
		MTL::CommandBuffer* m_CommandBuffer = nullptr;
		MTL::RenderCommandEncoder* m_Encoder = nullptr;
		MTL::Buffer* m_IndexBuffer = nullptr;
		Pipeline* m_BoundPipeline = nullptr;
        std::map<std::pair<Pipeline*, Ref<void>>, NS::SharedPtr<MTL::Buffer>> m_MaterialPages;
        Ref<void> m_Material;
        uint32_t m_SelectedIndex = 0;
	};
} // namespace Mixture::Metal

#endif
