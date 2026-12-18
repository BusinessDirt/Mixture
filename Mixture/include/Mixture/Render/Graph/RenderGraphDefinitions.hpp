#pragma once

/**
 * @file RenderGraphDefinitions.hpp
 * @brief Definitions for RenderGraph nodes, resources, and barriers.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/Graph/RenderGraphHandle.hpp"
#include "Mixture/Render/RHI/RHI.hpp"

#include <string>
#include <vector>
#include <functional>

namespace Mixture
{

    namespace RHI
    {
        class ICommandList; // Forward Declaration
    }

    class RenderGraphRegistry; // Forward Declaration
    class RenderGraphBuilder; // Forward Declaration

    /**
     * @brief Interface for stateful render-graph passes allocated from the graph arena.
     *
     * Implementations must be trivially destructible because the arena releases all
     * pass storage at once when the graph is cleared.
     */
    class RenderPass
    {
    public:
        virtual void Setup(RenderGraphBuilder& builder) = 0;
        virtual void Execute(const RenderGraphRegistry& registry, RHI::ICommandList* commandList) const = 0;
    };

    /**
     * @brief Represents a resource barrier to transition resource states between passes.
     */
    struct RGBarrier
    {
        RGResourceHandle Resource;
        RHI::ResourceState Before;
        RHI::ResourceState After;
        // Flags like "Flush L2 Cache" or "Memory Access" can be added here
    };

    /**
     * @brief Defines how a resource is written to (Attachment Info).
     */
    struct RGAttachmentInfo
    {
        RGResourceHandle Handle;
        RHI::LoadOp LoadOp = RHI::LoadOp::Clear;
        RHI::StoreOp StoreOp = RHI::StoreOp::Store;
        float ClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float DepthClearValue = 1.0f;
        uint8_t StencilClearValue = 0;
        RGResourceHandle Resolve;
        // Builder inserts a separate write for dependency, barrier and lifetime tracking.
        bool ResolveOnly = false;
    };

    enum class RGResourceType : uint8_t
    {
        Texture,
        Buffer,
        ImportedTexture,
        ImportedBuffer
    };

    /**
     * @brief Represents a resource node in the render graph (The "Data").
     * Can be a Texture or a Buffer.
     */
    struct RGResourceNode
    {
        RGResourceHandle Handle;
        std::string Name;
        RGResourceType Type;

        // Descriptors (Only one is valid based on Type)
        RHI::TextureDesc TextureDesc;
        RHI::BufferDesc BufferDesc;

        // External Pointers (For imports)
        RHI::ITexture* ExternalTexture = nullptr;
        RHI::IBuffer* ExternalBuffer = nullptr;

        // --- Lifetime Metadata ---

        /** @brief Index of the first pass that uses this resource. Initialize to -1 to indicate "Not Used". */
        int32_t FirstPassIndex = -1;
        /** @brief Index of the last pass that uses this resource. */
        int32_t LastPassIndex = -1;
    };

    /**
     * @brief Represents a pass node in the render graph (The "Logic").
     */
    struct RGPassNode
    {
        std::string Name;

        // Dependencies (Built during Setup phase)
        Vector<RGResourceHandle> Reads;
        Vector<RGAttachmentInfo> Writes; // Texture Attachments
        Vector<RGResourceHandle> BufferWrites; // Buffer/Storage writes

        Vector<RGBarrier> Barriers;

        /**
         * @brief Prevents culling when the pass performs work outside declared resources.
         */
        bool HasSideEffects = false;
        size_t RecordingIndex = 0;

        /**
         * @brief The actual execution logic (Recorded lambda).
         * We pass the Registry so you can look up the REAL texture later.
         */
        std::function<void(RenderGraphRegistry&, RHI::ICommandList*)> Execute;
    };

    /** CPU-only frame plan. Callbacks and imported handles belong to this frame. */
    struct RGExecutionPlan
    {
        Vector<RGPassNode> Passes;
        Vector<RGResourceNode> Resources;
        Vector<Vector<RGResourceHandle>> Releases;

        /** Validate and compile in place without touching a device or recording commands. */
        void Compile();

    private:
        void CalculateBarriers();
    };

    namespace RenderGraphAlgorithms
    {
        /**
         * @brief Removes passes whose transient outputs cannot affect a graph output.
         *
         * Writes to imported resources and explicitly side-effecting passes are
         * graph roots. Passes without declared writes are retained for backward
         * compatibility because their external effects cannot be inferred.
         */
        void CullPasses(Vector<RGPassNode>& passes, const Vector<RGResourceNode>& resources);

        /**
         * @brief Orders passes while preserving all implicit resource hazards.
         *
         * Pass declaration order defines the order of conflicting accesses. The
         * sort may only reorder independent passes and remains stable for passes
         * that are simultaneously ready.
         *
         * @param passes Passes to sort in-place.
         * @return true when a complete ordering was produced.
         */
        bool SortPasses(Vector<RGPassNode>& passes);

        /**
         * @brief Calculates first and last pass use for every virtual resource.
         */
        void CalculateResourceLifetimes(const Vector<RGPassNode>& passes, Vector<RGResourceNode>& resources);
    }
}
