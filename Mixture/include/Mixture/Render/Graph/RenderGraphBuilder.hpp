#pragma once

/**
 * @file RenderGraphBuilder.hpp
 * @brief Helper for defining pass resource usage.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "Mixture/Render/RHI/IPipeline.hpp"
#include "Mixture/Assets/IAsset.hpp"

namespace Mixture
{

	class RenderGraph; // Forward decl

	/**
	 * @brief Helper class to define resource usage (Reads/Writes) for a specific pass during setup.
	 */
	class RenderGraphBuilder
	{
	public:
		RenderGraphBuilder(RenderGraph& graph, RGPassNode& passNode);

		/**
		 * @brief Declares that this pass reads from a resource.
		 *
		 * @param handle The handle of the resource to read.
		 * @return RGResourceHandle The same handle (passed through).
		 */
		RGResourceHandle Read(RGResourceHandle handle);

		/** Declare a write during setup. The returned identity expires at graph Clear(). */
		ResourceVersion WriteVersion(RGResourceHandle handle, UseRange range = {});
		/** Read a particular write. Compile rejects uncovered ranges, conflicting live
		 * overwrites and mixing this read with another use of the same handle in this pass. */
		void ReadVersion(ResourceVersion version, UseRange range = {});

		/** Retain this pass as an externally observable result during compilation. */
		void SetRoot(RGRoot root)
		{
			m_PassNode.Root = root;
		}

		/** Declare a frame-local read of an immutable, already shader-readable
		 * graphics texture. Its owner must be retained by the calling pass. */
		void ReadSampled(RHI::ITexture& texture);

		/** Retain the sampled allocation and resolve its last submitted state at execution. */
		void ReadSampled(const Ref<RHI::ITexture>& texture);

		/** Retain a published vertex or index buffer and synchronize its prior queue use. */
		void ReadGeometry(const Ref<RHI::IBuffer>& buffer);

		/** Opt in to worker execution for the graphics frame path. Capture only
		 * immutable inputs, declare all resource uses and never submit or touch UI.
		 */
		void AllowParallelRecording()
		{
			m_PassNode.ParallelRecording = true;
		}

		/** Select the logical queue for this pass. Defaults to graphics. */
		void SetQueue(QueueKind queue)
		{
			m_PassNode.Queue = queue;
		}

		/** Declare one non-attachment use. Use ReadWrite for an in-place storage update.
		 * Invalid handles throw immediately. Compile checks stage, queue and state compatibility.
		 */
		void Use(RGResourceHandle handle, RGStage stages, RGAccess access, RHI::ResourceState state);

		/**
		 * @brief Declares that this pass writes to a resource.
		 *
		 * @param handle The handle of the resource to write.
		 * @return RGResourceHandle The same handle. Writes replace contents in declaration order.
		 */
		RGResourceHandle Write(RGResourceHandle handle);

		/**
		 * @brief Declares that this pass writes to a resource with specific attachment settings.
		 *
		 * @param info The attachment info (handle, load/store ops, clear color).
		 * @return RGResourceHandle The handle from the info.
		 */
		RGResourceHandle Write(const RGAttachmentInfo& info);

		/** Write a fresh transient texture with the source shape and format.
		 * No contents are copied. Declare Read(source) separately to sample the old version.
		 * The name must be unique. Both handles remain valid for this graph.
		 */
		RGResourceHandle WriteNewVersion(RGResourceHandle source, const std::string& name);

		/**
		 * @brief Keeps this pass even when it has no live graph resource output.
		 *
		 * Use this for external effects that cannot be represented by a resource
		 * read or write.
		 */
		void SetSideEffect();

		/**
		 * @brief Creates a new internal transient resource for this pass.
		 *
		 * @param name The name of the resource.
		 * @param desc The description of the texture to create.
		 * @return RGResourceHandle A handle to the created resource.
		 */
		RGResourceHandle CreateTexture(const std::string& name, const RHI::TextureDesc& desc);

		/**
		 * @brief Creates a new internal transient buffer for this pass.
		 *
		 * @param name The name of the resource.
		 * @param desc The description of the buffer to create.
		 * @return RGResourceHandle A handle to the created resource.
		 */
		RGResourceHandle CreateBuffer(const std::string& name, const RHI::BufferDesc& desc);

		/**
		 * @brief Loads a shader (or retrieves it from cache) using the AssetSystem.
		 *
		 * @param path Relative path to the shader source file (e.g. "Assets/Shader/Triangle.hlsl")
		 * @param stage The shader stage (Vertex, Fragment, etc.)
		 * @return RHI::IShader* Pointer to the loaded shader.
		 */
		RHI::IShader* LoadShader(const std::string& path, RHI::ShaderStage stage);

		/** @brief Resolves a shader handle for retention outside per-frame graph setup. */
		AssetHandle ResolveShader(const std::string& path);

		/** @brief Loads a shader from a previously resolved handle without path or metadata work. */
		RHI::IShader* LoadShader(AssetHandle handle, RHI::ShaderStage stage,
								 RHI::MaterialMode mode = RHI::MaterialMode::None);

		/**
		 * @brief Creates (or retrieves from cache) a pipeline state object.
		 * Automatically fills in the Color/Depth attachment formats based on the pass Writes.
		 *
		 * @param desc The pipeline description (Shaders, State). Formats can be left empty.
		 * @return RHI::IPipeline* The created pipeline.
		 */
		RHI::IPipeline* CreatePipeline(RHI::PipelineDesc& desc);

	private:
		RenderGraph& m_Graph;
		RGPassNode& m_PassNode;

		Vector<RHI::Format> m_CurrentColorFormats;
		uint32_t m_Samples = 0;
		RHI::Format m_CurrentDepthFormat = RHI::Format::Undefined;
	};
} // namespace Mixture
