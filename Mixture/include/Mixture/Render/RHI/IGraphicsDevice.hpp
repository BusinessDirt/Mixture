#pragma once

#include "Mixture/Render/RHI/Completion.hpp"
#include <stdexcept>
#include <bit>

/**
 * @file IGraphicsDevice.hpp
 * @brief Interface for the graphics device, acting as a factory for resources.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/RHI/IBuffer.hpp"
#include "Mixture/Render/RHI/IPipeline.hpp"
#include "Mixture/Render/RHI/ITexture.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"

#include <string>
#include <span>
#include <optional>
#include <limits>

namespace Mixture::RHI
{
	inline std::optional<size_t> GetTextureUploadSize(const TextureDesc& desc)
	{
		const size_t stride = GetFormatStride(desc.PixelFormat);

		if (desc.Width == 0 || desc.Height == 0 || stride == 0)
			return std::nullopt;

		if (static_cast<size_t>(desc.Width) > std::numeric_limits<size_t>::max() / static_cast<size_t>(desc.Height))
			return std::nullopt;

		const size_t pixels = static_cast<size_t>(desc.Width) * static_cast<size_t>(desc.Height);

		if (pixels > std::numeric_limits<size_t>::max() / stride)
			return std::nullopt;

		return pixels * stride;
	}

	inline bool IsBufferUploadValid(const BufferDesc& desc, std::span<const std::byte> data)
	{
		return desc.Size > 0 && desc.Size <= std::numeric_limits<size_t>::max() && (data.empty() || data.size() == desc.Size);
	}

	inline bool IsTextureUploadValid(const TextureDesc& desc, std::span<const std::byte> data)
	{
		if (desc.Samples != 1 && (!data.empty() || !std::has_single_bit(desc.Samples) || desc.Samples > 64 || (desc.Usage != TextureUsage::ColorAttachment && desc.Usage != TextureUsage::DepthStencilAttachment)))
			return false;
		const auto requiredSize = GetTextureUploadSize(desc);
		return requiredSize && (data.empty() || data.size() == *requiredSize);
	}

	/**
	 * Interface for the graphics device.
	 */
	class IGraphicsDevice
	{
	public:
		/**
		 * Virtual destructor.
		 */
		virtual ~IGraphicsDevice() = default;

        /** Slot-owned color attachments sharing one memory range. Destroy
         * borrowed-image wrappers before their native images and backing. */
        struct ColorRegion
        {
            Ref<void> Storage;
            Vector<Scope<ITexture>> Images;
        };

        /** Application thread. Return null to request ordinary pooled images
         * if native placement cannot satisfy the descriptor or requirements. */
        virtual Ref<ColorRegion> CreateColorRegion(const TextureDesc&, size_t) { return {}; }

        /** Requires distinct placed images and explicit alias activation barriers. */
        virtual bool SupportsColorImageReuse() const { return false; }

        /** True when the fixed material page and dynamically uniform index are supported. */
        virtual bool SupportsMaterialIndexing() const { return false; }

		/** Bit mask of supported attachment sample counts. Legacy devices are single-sampled. */
		virtual uint32_t AttachmentSamples(Format) const
		{
			return 1;
		}

		/** Largest common count no higher than requested, or zero when incompatible. */
		uint32_t ChooseSamples(uint32_t requested, std::span<const Format> colors, Format depth) const
		{
			uint32_t mask = 127;
			for (auto format : colors)
				mask &= AttachmentSamples(format);
			if (depth != Format::Undefined)
				mask &= AttachmentSamples(depth);
			for (uint32_t count = 64; count; count >>= 1)
				if (count <= requested && (mask & count))
					return count;
			return 0;
		}

		// ---------------------------------------------------------------------
		// Resource Creation (Factory Methods)
		// ---------------------------------------------------------------------

		/**
		 * Creates a shader from a binary blob (SPIR-V / DXIL).
		 *
		 * @param data Pointer to the shader bytecode.
		 * @param size Size of the bytecode in bytes.
		 * @param stage The shader stage.
		 * @param identity Stable logical identity and code version.
		 * @return A reference to the created shader.
		 */
		virtual Ref<IShader> CreateShader(const void* data, size_t size, ShaderStage stage,
										  ShaderIdentity identity, const ShaderReflectionData& reflection) = 0;

		/**
		 * Creates a buffer (Vertex, Index, Uniform).
		 *
		 * @param desc The buffer description.
		 * @param initialData Optional pointer to data to upload to the buffer.
		 * @return A reference to the created buffer.
		 */
		virtual Ref<IBuffer> CreateBuffer(const BufferDesc& desc,
										  std::span<const std::byte> initialData = {}) = 0;

		/**
		 * Creates a texture (Empty or from data).
		 *
		 * @param desc The texture description.
		 * @param initialData Optional pointer to raw pixel data (must match format/size).
		 * @return A reference to the created texture.
		 */
		virtual Ref<ITexture> CreateTexture(const TextureDesc& desc,
											std::span<const std::byte> initialData = {}) = 0;

		/**
		 * Creates the PSO (Pipeline State Object).
		 *
		 * @param desc The pipeline description.
		 * @return A reference to the created pipeline.
		 */
		virtual Ref<IPipeline> CreatePipeline(const PipelineDesc& desc) = 0;

        /** Build a compute pipeline from a borrowed compute shader and its reflected storage bindings. */
        virtual Ref<IPipeline> CreateComputePipeline(IShader&)
        {
            throw std::logic_error("Compute pipelines are unavailable on this device");
        }

		// ---------------------------------------------------------------------
		// Frame Management
		// ---------------------------------------------------------------------

		/**
		 * Waits for the GPU to finish all work (useful for resizing/shutdown).
		 */
		virtual void WaitForIdle() = 0;

        /** On the application thread, validate an external token before ordering new work behind it. */
        virtual bool HasSubmitted(QueueToken) const { return false; }

        /** Poll this device's submitted uses. Device failure throws. Legacy devices issue no tokens. */
        virtual bool IsComplete(const CompletionSet& uses) const { return uses.Empty(); }
	};
} // namespace Mixture::RHI
