#pragma once

/**
 * @file IPipeline.hpp
 * @brief Interface for pipeline state objects and shaders.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/RHI/RenderStates.hpp"
#include "Mixture/Render/RHI/RenderFormats.hpp"
#include "Mixture/Render/RHI/ShaderDefinitions.hpp"

#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"

#include <stdexcept>
#include <set>
#include <vector>
#include <algorithm>
#include <array>
#include <optional>
#include <string>

namespace Mixture::RHI
{

	/**
	 * @brief Interface representing a compiled shader module.
	 */
	class IShader
	{
	public:
		/**
		 * @brief Virtual destructor.
		 */
		virtual ~IShader() = default;

		/** @brief Gets the stable, versioned identity of this shader. */
		virtual ShaderIdentity GetIdentity() const = 0;

		/**
		 * @brief Retrieves the stage of this shader.
		 * @return The ShaderStage of this shader.
		 */
		virtual ShaderStage GetStage() const = 0;
	};

	/**
	 * @brief Descriptor structure used to create a pipeline state object.
	 */
	struct PipelineDesc
	{
		/**
		 * @brief Pointer to the vertex shader.
		 */
		IShader* VertexShader = nullptr;

		/**
		 * @brief Pointer to the fragment shader.
		 * Can be nullptr for depth-only passes.
		 */
		IShader* FragmentShader = nullptr;

		/**
		 * @brief Configuration for the rasterizer stage.
		 */
		RasterizerState Rasterizer;

		/**
		 * @brief Configuration for depth and stencil testing.
		 */
		DepthStencilState DepthStencil;

		/**
		 * @brief Configuration for color blending.
		 */
		BlendState Blend;

		/**
		 * @brief The primitive topology (e.g., triangles, lines).
		 */
		PrimitiveTopology Topology = PrimitiveTopology::TriangleList;

		/**
		 * @brief List of formats for the color attachments.
		 */
		Vector<Format> ColorAttachmentFormats;

		/**
		 * @brief Format of the depth attachment.
		 */
		Format DepthAttachmentFormat = Format::Undefined;

		/**
		 * @brief Debug name for the pipeline.
		 */
		const char* DebugName = "Unnamed Pipeline";

		/** Binding indexed by shader location. Empty packs all attributes in stream zero. */
		Vector<uint32_t> VertexBindings;
		uint32_t Samples = 1;

		bool operator==(const PipelineDesc& other) const
		{
			return Samples == other.Samples && VertexBindings == other.VertexBindings && VertexShader == other.VertexShader &&
				   FragmentShader == other.FragmentShader &&
				   Rasterizer == other.Rasterizer &&
				   DepthStencil == other.DepthStencil &&
				   Blend == other.Blend &&
				   Topology == other.Topology &&
				   ColorAttachmentFormats == other.ColorAttachmentFormats &&
				   DepthAttachmentFormat == other.DepthAttachmentFormat;
		}
	};

	/** Packed per-vertex streams. Metal reserves buffer slots 20 through 30 for these. */
	struct VertexLayout
	{
		std::array<uint32_t, 11> Strides{};
		Vector<ShaderReflectionData::VertexAttribute> Attributes;
	};

	/** Validate reflection and compute offsets independently for each stream. */
	inline std::optional<VertexLayout> BuildVertexLayout(const PipelineDesc& desc, const ShaderReflectionData& reflection)
	{
		VertexLayout layout;
		layout.Attributes = reflection.InputAttributes;
		std::sort(layout.Attributes.begin(), layout.Attributes.end(),
				  [](const auto& a, const auto& b)
				  { return a.Location < b.Location; });
		uint32_t nextLocation = 0;
		for (auto& attr : layout.Attributes)
		{
			if (attr.Location >= 31 || attr.Location < nextLocation || !attr.Size || IsDepthFormat(attr.PixelFormat) || attr.Size != GetFormatStride(attr.PixelFormat))
				return std::nullopt;
			nextLocation = attr.Location + 1;
			if (!desc.VertexBindings.empty() && attr.Location >= desc.VertexBindings.size())
				return std::nullopt;
			const auto binding = desc.VertexBindings.empty() ? 0u : desc.VertexBindings[attr.Location];
			if (binding >= layout.Strides.size())
				return std::nullopt;
			auto& stride = layout.Strides[binding];
			if (!desc.VertexBindings.empty() || !attr.Offset)
				attr.Offset = stride;
			if (attr.Offset < stride || attr.Offset > 2048 - attr.Size)
				return std::nullopt;
			stride = attr.Offset + attr.Size;
		}
		if (!desc.VertexBindings.empty() && desc.VertexBindings.size() != nextLocation)
			return std::nullopt;
		return layout;
	}

    /** Portable compute contract uses single storage buffers in descriptor set zero. */
    inline void ValidateComputeBindings(const ShaderReflectionData& reflection)
    {
        if (!reflection.Textures.empty() || !reflection.UniformBuffers.empty() || !reflection.StorageImages.empty() ||
            !reflection.PushConstants.empty() || !reflection.Samplers.empty())
            throw std::invalid_argument("Compute pipelines currently accept storage buffers only");
        std::set<uint32_t> logical, native;
        for (const auto& binding : reflection.StorageBuffers)
        {
            const auto slot = binding.NativeBinding.value_or(binding.Binding);
            if (binding.Set || binding.Count != 1 || binding.Type != ShaderReflectionData::ResourceType::StorageBuffer ||
                slot >= 31 || !logical.insert(binding.Binding).second || !native.insert(slot).second)
                throw std::invalid_argument("Invalid or duplicate compute storage binding");
        }
    }

	/**
	 * @brief Interface representing a graphics pipeline state object.
	 */
	class IPipeline
	{
	public:
		/**
		 * @brief Virtual destructor.
		 */
		virtual ~IPipeline() = default;

		/** @brief Returns whether backend pipeline construction completed successfully. */
		virtual bool IsValid() const = 0;

		virtual const ShaderReflectionData* GetShaderReflectionData() const = 0;
	};
} // namespace Mixture::RHI
