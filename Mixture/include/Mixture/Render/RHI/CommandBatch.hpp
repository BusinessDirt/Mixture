#pragma once

#include "Mixture/Core/Base.hpp"
#include "Mixture/Render/RHI/Completion.hpp"
#include "Mixture/Render/RHI/ResourceStates.hpp"

#include <functional>
#include <cstddef>
#include <cstdint>

namespace Mixture
{
    enum class QueueKind : uint8_t { Graphics, Compute, Transfer };

    /** Device-local physical queue IDs. The default serializes all work on graphics. */
    struct QueueMapping
    {
        uint32_t Graphics = 0;
        uint32_t Compute = 0;
        uint32_t Transfer = 0;

        /** Reject unknown queues instead of falling back to a different capability. */
        uint32_t Resolve(QueueKind queue) const;
    };

    enum class RGAccess : uint8_t { None, Read, Write, ReadWrite };

    /** Pipeline stage mask. Multiple consumers may contribute to the same wait. */
    enum class RGStage : uint32_t
    {
        None = 0,
        Transfer = 1 << 0,
        Compute = 1 << 1,
        VertexInput = 1 << 2,
        Vertex = 1 << 3,
        Fragment = 1 << 4,
        ColorOutput = 1 << 5,
        DepthStencil = 1 << 6,
        AllCommands = 1 << 7
    };

    constexpr RGStage operator|(RGStage a, RGStage b)
    {
        return static_cast<RGStage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
    }

    struct QueueWait
    {
        size_t Producer;
        RGStage Stages;
    };

    namespace RHI
    {
        class ICommandList;
        class ITexture;
        class IBuffer;

        /** One native transition. Exactly one resource is borrowed during encoding. */
        struct Barrier
        {
            IBuffer* Buffer;
            ITexture* Texture;
            ResourceState Before;
            ResourceState After;
            RGStage SourceStages;
            RGStage DestinationStages;
            uint32_t SourceQueue;
            uint32_t DestinationQueue;
            bool Release;
            uint64_t Offset = 0;
            uint64_t Count = UINT64_MAX;
            /** Order previous color writes before a distinct image takes over their memory. */
            bool ActivateColorAlias = false;
        };

        /** Ordered, offscreen commands. Waits reference earlier batch indices. */
        struct CommandBatch
        {
            QueueKind Kind = QueueKind::Graphics;
            uint32_t PhysicalQueue = 0;
            bool NeedsCompute = false;
            Vector<QueueWait> Waits;
            std::function<void(ICommandList&)> Record;
            /** Application-thread publication before the next batch starts. */
            std::function<void(QueueToken)> Accepted = {};
        };
    }
}
