#include "mxpch.hpp"
#include "Mixture/Core/Memory/FrameArena.hpp"

#include <algorithm>

namespace Mixture
{
    FrameArena::FrameArena(size_t bytes, size_t fallbackBytes)
        : m_Primary(bytes), m_FallbackBytes(fallbackBytes)
    {
    }

    void FrameArena::Account(bool success)
    {
        if (!success)
            ++m_Exhaustions;
        const size_t used = m_Primary.GetUsedMemory() + (m_Fallback ? m_Fallback->GetUsedMemory() : 0);
        m_PeakBytes = std::max(m_PeakBytes, used);
    }

    bool FrameArena::TryReset(bool cpuDone, std::span<const RHI::QueueToken> pending)
    {
        if (!cpuDone)
            return false;
        for (const auto token : pending)
            if (token.Value)
                return false;
        m_Primary.Reset();
        if (m_Fallback)
            m_Fallback->Reset();
        return true;
    }
}
