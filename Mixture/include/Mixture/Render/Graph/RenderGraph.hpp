#pragma once

/**
 * @file RenderGraph.hpp
 * @brief Main RenderGraph class for managing passes and resources.
 */

#include "Mixture/Core/Base.hpp"
#include "Mixture/Core/Time.hpp"
#include "Mixture/Render/Graph/CompiledRenderGraph.hpp"
#include "Mixture/Core/Memory/FrameArena.hpp"

#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "Mixture/Render/Graph/RenderGraphBuilder.hpp"
#include "Mixture/Render/Graph/RenderGraphRegistry.hpp"
#include "Mixture/Render/Graph/RenderGraphResourceCache.hpp"

#include <filesystem>
#include <concepts>
#include <unordered_map>

namespace Mixture
{
    class RenderStats;

    /** Accepted physical queue frontiers and one token per live pass in graph order. */
    struct SubmissionReceipt
    {
        RHI::CompletionSet Accepted;
        Vector<RHI::QueueToken> Tokens;
        double RecordingMs = 0;
    };


	/**
	 * @brief Manages the render graph, including pass creation, compilation, and execution.
	 */
	class RenderGraph
	{
	public:
		RenderGraph(RHI::IGraphicsDevice& device, GraphPlanCache::Hash hash = nullptr)
			: m_PassAllocator(64 * 1024, 8 * 1024), m_Plans(hash), m_Cache(device)
		{
			m_Plan.Passes.reserve(64);
			m_Plan.Resources.reserve(128);
			m_ResourceLookup.reserve(128);
			m_Plan.Releases.reserve(64);
		}

		/**
		 * @brief Resets the render graph, clearing all passes and resources.
		 * Call after all CPU recorders join. Submitted resources remain pinned by the context.
		 */
		void Clear();

        /** Owner-thread lifetime metrics, borrowed until graph destruction. */
        const FrameArena& DeclarationArena() const { return m_PassAllocator; }

		/** Adds a stateful, class-based pass while retaining arena ownership. */
		template <typename PassT, typename... Args>
			requires std::derived_from<PassT, RenderPass>
		void AddPass(const std::string& name, Args&&... args)
		{
			static_assert(std::is_trivially_destructible_v<PassT>,
						  "RenderGraph pass classes must be trivially destructible");

			PassT* data = m_PassAllocator.Alloc<PassT>(std::forward<Args>(args)...);
			if (!data)
				throw std::bad_alloc();

            BeginDeclaration();
            auto& pass = m_Plan.Passes.emplace_back();
			pass.Name = name;
			try
			{
				RenderGraphBuilder builder(*this, pass);
				data->Setup(builder);
			}
			catch (...)
			{
				m_Plan.Passes.pop_back();
				throw;
			}

			pass.Execute = [data](const RenderGraphRegistry& registry, RHI::ICommandList* commandList)
			{
				data->Execute(registry, commandList);
			};
		}

		/**
		 * @brief Adds a new render pass to the graph.
		 *
		 * @tparam DataT A struct defining the pass data (inputs/outputs).
		 * @param name The name of the pass (for debugging/profiling).
		 * @param setup The setup function where resources are declared.
		 * @param execute The execution function where commands are recorded.
		 */
		template <typename PassData>
			requires(!std::derived_from<PassData, RenderPass>)
		void AddPass(const std::string& name,
					 std::function<void(RenderGraphBuilder&, PassData&)> setup,
					 std::function<void(const RenderGraphRegistry&, const PassData&, RHI::ICommandList*)> execute)
		{
			static_assert(std::is_trivially_destructible<PassData>::value, "RenderGraph PassData must be trivially destructible (POD). Do not use std::vector or std::string inside PassData!");

			auto data = m_PassAllocator.Alloc<PassData>();
			if (!data)
				throw std::bad_alloc();

            BeginDeclaration();
            auto& pass = m_Plan.Passes.emplace_back();
			pass.Name = name;

			RenderGraphBuilder builder(*this, pass);
			setup(builder, *data);

			pass.Execute = [=](const RenderGraphRegistry& registry, RHI::ICommandList* cmdList)
			{
				execute(registry, *data, cmdList);
			};
		}

		/**
		 * @brief Compiles the render graph.
		 * On the owner thread, compile all declarations together. Advance capabilityEpoch
         * when supported device operations change. Invalid declarations throw before caching.
		 */
		void Compile(QueueMapping queues = {}, uint64_t capabilityEpoch = 0);

        /** Last compile on the owner thread. Compilation is zero on cache hits. */
        GraphTimings Timings() const { return m_Timings; }

        /** Opt in for this graph. Defaults to serial and persists across Clear().
         * Explicit offscreen ExecuteBatches submissions remain serial.
         */
        void SetParallelRecording(bool enabled) { m_ParallelRecording = enabled; }

		/** Keep a resource alive until this frame slot is safe to reuse. */
		void Retain(Ref<void> resource)
		{
			m_FrameResources.push_back(std::move(resource));
		}

		size_t FrameAllocations() const
		{
			return m_Cache.FrameAllocations();
		}

        /** Enable distinct color images to share a memory region on capable devices for subsequent pooled recordings. */
        void SetTransientReuse(bool enabled) { m_ReuseColorImages = enabled; }

		/** Valid until the next graph mutation or Clear. */
		bool ReusedPlan() const
		{
			return m_ReusedPlan;
		}

		const RGExecutionPlan& GetPlan() const
		{
			return m_Plan;
		}

		/** Writes graph diagnostics as JSON to an explicit caller-selected path. */
		bool DumpDiagnostics(const std::filesystem::path& outputPath) const;

		/**
		 * @brief Executes the compiled render graph.
		 *
		 * @param cmdList The command list to record commands into.
		 * @param context The graphics context (for resource creation).
		 */
		void Execute(RHI::ICommandList* cmdList, RHI::IGraphicsContext* context);

        /**
         * Submit self-contained offscreen passes in compiled order. Fresh textures
         * must start in the Undefined state. Use the shared import overloads for
         * persistent resources. The result contains one token per graph pass,
         * excluding internal synchronization commands.
         * Throws before dependent passes if recording or submission fails.
         */
        Vector<RHI::QueueToken> ExecuteBatches(RHI::IGraphicsContext& context);

        /** Submit the current instance on the application thread, preserving an
         * active lease for Present. Rejection throws after publishing the accepted
         * prefix. All worker callbacks finish before their submission.
         */
        SubmissionReceipt ExecuteFrame(RHI::IGraphicsContext& context, RenderStats* stats = nullptr);

        /** Retain a persistent allocation for batch execution. The first use
         * requires explicit readiness unless an upload already published it.
         * Keep all subsequent GPU accesses in this context's batch path.
         */
        template<class T>
            requires (std::derived_from<T, RHI::IBuffer> || std::derived_from<T, RHI::ITexture>)
        RGResourceHandle ImportResource(const std::string& name, const Ref<T>& resource,
                                        std::optional<RHI::ExternalState> initial = std::nullopt)
        {
            const auto handle = ImportResource(name, resource.get());
            m_Imports.emplace(handle.ID, PersistentImport{resource->History(), initial});
            Retain(resource);
            return handle;
        }

        /** Import the current drawable for color output. The context's primary
         * list owns both presentation transitions. Record within the lease.
         */
        RGResourceHandle ImportResource(const std::string& name, const RHI::FrameLease& frame);

        /**
         * @brief Imports an external texture resource into the graph.
         * The caller owns its lifetime and the initial layout is undefined.
         * Use the lease overload for acquired drawables.
		 * Returns a handle that passes can use to Write() to it.
		 *
		 * @param name The name of the resource.
		 * @param resource The external texture resource.
		 * @return RGResourceHandle A handle to the imported resource.
		 */
		RGResourceHandle ImportResource(const std::string& name, RHI::ITexture* resource);

		/**
		 * @brief Imports an external buffer resource into the graph.
		 *
		 * @param name The name of the resource.
		 * @param resource The external buffer resource.
		 * @return RGResourceHandle A handle to the imported resource.
		 */
		RGResourceHandle ImportResource(const std::string& name, RHI::IBuffer* resource);

		/**
		 * @brief Creates a new internal resource (transient) for the graph.
		 *
		 * @param name The name of the resource.
		 * @param desc The description of the texture to create.
		 * @return RGResourceHandle A handle to the created resource.
		 */
		RGResourceHandle CreateResource(const std::string& name, const RHI::TextureDesc& desc);

		/**
		 * @brief Creates a new internal buffer (transient) for the graph.
		 *
		 * @param name The name of the resource.
		 * @param desc The description of the buffer to create.
		 * @return RGResourceHandle A handle to the created resource.
		 */
		RGResourceHandle CreateResource(const std::string& name, const RHI::BufferDesc& desc);

		/**
		 * @brief Gets the current pass node being processed.
		 * Internal getter for the Builder.
		 *
		 * @return RGPassNode& Reference to the current pass node.
		 */
		RGPassNode& GetCurrentPass()
		{
			return m_Plan.Passes.back();
		}

		/**
		 * @brief Retrieves an existing resource handle by name.
		 *
		 * @param name The name of the resource to find.
		 * @return RGResourceHandle The handle if found, or an invalid handle.
		 */
		RGResourceHandle GetResource(const std::string& name) const;

		/**
		 * @brief Maps a resource alias name to a target resource name.
		 *
		 * @param aliasName The alias name (e.g. "Backbuffer").
		 * @param targetName The target resource name (e.g. "ViewportTarget" or "SwapchainBackbuffer").
		 */
		void AddAlias(std::string aliasName, std::string targetName);

		/**
		 * @brief Clears all registered resource aliases.
		 */
		void ClearAliases();

		/**
		 * @brief Retrieves the description of a texture resource by handle.
		 *
		 * @param handle The handle of the resource.
		 * @return const RHI::TextureDesc& The description of the resource.
		 */
		const RHI::TextureDesc& GetTextureDesc(RGResourceHandle handle) const;

		/**
		 * @brief Retrieves the description of a buffer resource by handle.
		 *
		 * @param handle The handle of the resource.
		 * @return const RHI::BufferDesc& The description of the resource.
		 */
		const RHI::BufferDesc& GetBufferDesc(RGResourceHandle handle) const;

		const RGResourceNode& GetResourceNode(RGResourceHandle handle) const;
		void AddTextureUsage(RGResourceHandle handle, RHI::TextureUsage usage);

    private:
        enum class Execution { Borrowed, Frame, Offscreen };
        SubmissionReceipt ExecuteFrame(GraphPlanCache::RenderGraphInstance& instance, RHI::IGraphicsContext& context,
                                       Execution mode, RHI::ICommandList* borrowed, RenderStats* stats);
        Vector<Ref<void>> Realize(RHI::IGraphicsContext& context, bool pooled);
        void RecordOne(size_t index, RHI::ICommandList* list, std::span<const RGBarrier> incoming) const;
        void ReleaseTransientHandles(size_t passIndex);
        size_t IndependentEnd(size_t first) const;
        void RecordPass(const RGPassNode& pass, RHI::ICommandList* cmdList) const;
        void RecordBarriers(RHI::ICommandList* cmdList, std::span<const RGBarrier> barriers, bool release = false) const;
		RGResourceHandle NextResourceHandle();

        void BeginDeclaration()
        {
            if (m_Plan.Resources.empty() && m_Plan.Passes.empty())
                m_DeclarationTimer.Reset();
        }

	private:
		FrameArena m_PassAllocator;

		friend class RenderGraphBuilder;
		Vector<Ref<void>> m_FrameResources;
        struct PersistentImport
        {
            RHI::ResourceId Identity;
            std::optional<RHI::ExternalState> Initial;
        };
        std::unordered_map<uint32_t, PersistentImport> m_Imports;

        Timer m_DeclarationTimer;
        GraphTimings m_Timings;
        Vector<bool> m_Activations;
        bool m_ReuseColorImages = false;
        GraphPlanCache m_Plans;
		bool m_ReusedPlan = false;
        bool m_ParallelRecording = false;
		GraphPlanCache::RenderGraphInstance m_Plan;
		std::unordered_map<std::string, RGResourceHandle> m_ResourceLookup;
		std::unordered_map<std::string, std::string> m_Aliases;

		RenderGraphRegistry m_Registry;
		RenderGraphResourceCache m_Cache;
	};
} // namespace Mixture
