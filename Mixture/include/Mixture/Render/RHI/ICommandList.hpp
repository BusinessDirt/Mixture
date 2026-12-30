#pragma once

#include "Mixture/Render/RHI/MaterialTable.hpp"

/**
 * @file ICommandList.hpp
 * @brief Interface for recording GPU commands.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/RHI/CommandBatch.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"
#include "Mixture/Render/RHI/ResourceStates.hpp"

#include "Mixture/Render/RenderStats.hpp"
#include <map>
#include <stdexcept>
#include <vector>

namespace Mixture::RHI
{
	/**
	 * Helper struct for Dynamic Rendering (Vulkan 1.3).
	 */
	struct RenderingAttachment
	{
		/**
		 * The texture to write to.
		 */
		ITexture* Image = nullptr;

		/**
		 * Clear or Load existing?
		 */
		RHI::LoadOp LoadOp = LoadOp::Clear;

		/**
		 * Store operation.
		 */
		RHI::StoreOp StoreOp = StoreOp::Store;

		/**
		 * Clear color.
		 */
		float ClearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};

		/**
		 * Depth clear value.
		 */
		float DepthClearValue = 1.0f;
		uint8_t StencilClearValue = 0;

		/** Borrowed single-sample color target, already transitioned to color attachment state. */
		ITexture* Resolve = nullptr;
	};

	/**
	 * Structure describing rendering information.
	 */
	struct RenderingInfo
	{
		/**
		 * List of color attachments.
		 */
		Vector<RenderingAttachment> ColorAttachments;

		/**
		 * Pointer to the depth attachment.
		 */
		RenderingAttachment* DepthAttachment = nullptr;

		/**
		 * Render Area X coordinate.
		 */
		uint32_t RenderAreaX = 0;

		/**
		 * Render Area Y coordinate.
		 */
		uint32_t RenderAreaY = 0;

		/**
		 * Render Area Width.
		 */
		uint32_t RenderAreaWidth = 0;

		/**
		 * Render Area Height.
		 */
		uint32_t RenderAreaHeight = 0;
	};

	/** Reject mismatched attachments before starting a native encoder. */
	inline bool ValidAttachments(const RenderingInfo& info)
	{
		const auto* depth = info.DepthAttachment ? info.DepthAttachment->Image : nullptr;
		if (info.DepthAttachment && (!depth || info.DepthAttachment->Resolve || !IsDepthFormat(depth->GetFormat())))
			return false;
		uint32_t samples = depth ? depth->GetSampleCount() : 0;
		for (const auto& attachment : info.ColorAttachments)
		{
			auto* image = attachment.Image;
			if (!image || IsDepthFormat(image->GetFormat()) || (samples && samples != image->GetSampleCount()))
				return false;
			samples = image->GetSampleCount();
			if (auto* target = attachment.Resolve)
			{
				if (samples <= 1 || target->GetSampleCount() != 1 || image->GetFormat() != target->GetFormat() || !IsBlendable(image->GetFormat()) || image->GetWidth() != target->GetWidth() || image->GetHeight() != target->GetHeight())
					return false;
			}
		}
		return true;
	}

	/**
	 * Interface for a command list.
	 */
	class ICommandList
	{
	public:
        /** Bind all declared textures or the selected conventional image.
         * The caller retains the snapshot through completion, as for uniform buffers. */
        virtual void BindMaterial(const MaterialSnapshot&)
        {
            throw std::logic_error("This backend does not support material textures");
        }

        /** Call at native rendering boundaries. Rebind graphics state before the next RHI draw. */
        virtual void InvalidateGraphicsState() {}

        virtual ~ICommandList();
        ICommandList() = default;
        ICommandList(const ICommandList&) = delete;
        ICommandList& operator=(const ICommandList&) = delete;

		/** The frame owner outlives this list. Standalone lists use the legacy collector. */
		void SetStats(RenderStats& stats)
		{
			m_Stats = &stats;
		}

		RenderStats& Stats() const
		{
			return m_Stats ? *m_Stats : RenderStats::Get();
		}

		// ---------------------------------------------------------------------
		// Recording Control
		// ---------------------------------------------------------------------

		/**
		 * Begins command list recording.
		 */
		virtual void Begin() = 0;

		/**
		 * Ends command list recording.
		 */
		virtual void End() = 0;

		/**
		 * Starts a Dynamic Rendering block (replaces VkRenderPass).
		 *
		 * @param info The rendering information.
		 */
		virtual void BeginRendering(const RenderingInfo& info) = 0;

		/**
		 * Ends a Dynamic Rendering block.
		 */
		virtual void EndRendering() = 0;

		// ---------------------------------------------------------------------
		// State Setup
		// ---------------------------------------------------------------------

		/**
		 * Sets the viewport.
		 *
		 * @param x The X coordinate.
		 * @param y The Y coordinate.
		 * @param width The width.
		 * @param height The height.
		 * @param minDepth The minimum depth.
		 * @param maxDepth The maximum depth.
		 */
		virtual void SetViewport(float x, float y, float width, float height, float minDepth = 0.0f, float maxDepth = 1.0f) = 0;

		/**
		 * Sets the scissor rectangle.
		 *
		 * @param x The X coordinate.
		 * @param y The Y coordinate.
		 * @param width The width.
		 * @param height The height.
		 */
		virtual void SetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) = 0;

		// ---------------------------------------------------------------------
		// Binding
		// ---------------------------------------------------------------------

        /** Compute bindings are borrowed through submission completion. The graph must retain them. */
        virtual void BindComputePipeline(IPipeline&) { throw std::logic_error("Compute is unsupported"); }
        virtual void SetStorageBuffer(uint32_t, IBuffer&) { throw std::logic_error("Storage buffers are unsupported"); }
        /** Dispatch workgroups of one thread. All dimensions must be nonzero. */
        virtual void Dispatch(uint32_t, uint32_t, uint32_t) { throw std::logic_error("Dispatch is unsupported"); }
        /** Copy a nonempty, word-aligned prefix between distinct buffers. */
        virtual void CopyBuffer(IBuffer&, IBuffer&, size_t) { throw std::logic_error("Buffer copy is unsupported"); }
        /** One dependency boundary. Legacy command lists support only local state changes. */
        virtual void Barriers(std::span<const Barrier> barriers)
        {
            for (const auto& barrier : barriers)
            {
                if (barrier.SourceQueue != barrier.DestinationQueue || barrier.Release)
                    throw std::logic_error("Ownership transfers are unsupported");
                if (barrier.Texture)
                    PipelineBarrier(barrier.Texture, barrier.Before, barrier.After);
                else
                    PipelineBarrier(barrier.Buffer, barrier.Before, barrier.After);
            }
        }

		/**
		 * Binds a pipeline.
		 *
		 * @param pipeline The pipeline to bind.
		 */
		virtual void BindPipeline(IPipeline* pipeline) = 0;

		/**
		 * Binds a vertex buffer.
		 *
		 * @param buffer The buffer to bind.
		 * @param binding The binding index.
		 */
		virtual void BindVertexBuffer(IBuffer* buffer, uint32_t binding = 0) = 0;

		/**
		 * Binds an index buffer containing unsigned 32-bit indices.
		 *
		 * @param buffer The buffer to bind.
		 */
		virtual void BindIndexBuffer(IBuffer* buffer) = 0;

		/**
		 * Creates a pipeline image barrier for the specified texture.
		 *
		 * @param texture the texture to create the barrier for
		 * @param oldState the old state of the layout
		 * @param newState the new state of the layout
		 */
		virtual void PipelineBarrier(ITexture* texture, ResourceState oldState, ResourceState newState) = 0;
		virtual void PipelineBarrier(IBuffer* buffer, ResourceState oldState, ResourceState newState) = 0;

		// ---------------------------------------------------------------------
		// Push Constants (Fast, small data upload)
		// ---------------------------------------------------------------------

		/**
		 * Updates push constants.
		 *
		 * @param pipeline The pipeline layout compatible with the push constants.
		 * @param stage The shader stage flags.
		 * @param data Pointer to the data.
		 * @param size Size of the data in bytes.
		 */
		virtual void PushConstants(IPipeline* pipeline, ShaderStage stage, const void* data, uint32_t size) = 0;

		/**
		 * @brief Binds a uniform buffer to a specific binding point.
		 *
		 * @param binding The binding index.
		 * @param buffer The buffer to bind.
		 */
		virtual void SetUniformBuffer(uint32_t binding, IBuffer* buffer, uint32_t set = 0) = 0;

		/**
		 * @brief Binds a texture to a specific binding point.
		 *
		 * @param binding The binding index.
		 * @param texture The texture to bind.
		 */
		virtual void SetTexture(uint32_t binding, ITexture* texture, uint32_t set = 0) = 0;

		// ---------------------------------------------------------------------
		// Drawing
		// ---------------------------------------------------------------------

		/**
		 * Draws primitives.
		 *
		 * @param vertexCount The number of vertices to draw.
		 * @param instanceCount The number of instances to draw.
		 * @param firstVertex The index of the first vertex.
		 * @param firstInstance The instance ID of the first instance.
		 */
		virtual void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) = 0;

		/**
		 * Draws indexed primitives.
		 *
		 * @param indexCount The number of indices to draw.
		 * @param instanceCount The number of instances to draw.
		 * @param firstIndex The base index within the index buffer.
		 * @param vertexOffset The value added to the vertex index before indexing into the vertex buffer.
		 * @param firstInstance The instance ID of the first instance.
		 */
		virtual void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) = 0;

    protected:
        static void ValidateDispatch(IPipeline* pipeline, const std::map<uint32_t, IBuffer*>& storage,
                                     uint32_t x, uint32_t y, uint32_t z)
        {
            if (!x || !y || !z)
                throw std::invalid_argument("Dispatch dimensions must be nonzero");
            if (!pipeline)
                throw std::logic_error("Dispatch requires a compute pipeline");
            const auto& bindings = pipeline->GetShaderReflectionData()->StorageBuffers;
            if (bindings.size() != storage.size())
                throw std::logic_error("Compute storage binding count does not match reflection");
            for (const auto& binding : bindings)
                if (!storage.contains(binding.Binding) || storage.at(binding.Binding)->GetSize() < binding.Size)
                    throw std::logic_error("Missing or undersized compute storage buffer");
        }

        static void ValidateCopy(const IBuffer& source, const IBuffer& destination, size_t bytes)
        {
            if (!bytes || bytes % 4 || bytes > source.GetSize() || bytes > destination.GetSize() ||
                &source == &destination || (source.GetUsage() != BufferUsage::TransferSrc && source.GetUsage() != BufferUsage::Storage))
                throw std::invalid_argument("Invalid copy size, source usage or alias");
        }

        void BeginRecording();
        void RequireRecording() const
        {
            if (m_State != State::Standalone && m_State != State::Recording)
                throw std::logic_error("Command list is not recording");
        }
        void FinishRecording();
        /** Close any live native encoder before an unsubmitted frame is discarded. */
        virtual void DiscardRecording() noexcept {}

    private:
        friend class IGraphicsContext;
        enum class State { Standalone, Ready, Recording, Ended, Retired };
        State m_State = State::Standalone;
        class IGraphicsContext* m_Owner = nullptr;
        RenderStats* m_Stats = nullptr;
	};
} // namespace Mixture::RHI
