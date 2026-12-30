#pragma once

#include "Mixture/Core/Memory/ArenaAllocator.hpp"
#include "Mixture/Render/RHI/Completion.hpp"

#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace Mixture
{
    /** Single-owner scratch. Borrowers must finish before destruction or successful reset.
     * The optional fixed-size spill block is allocated on first use and reused thereafter.
     */
    class FrameArena
    {
    public:
        explicit FrameArena(size_t bytes, size_t fallbackBytes = 0);

        /** Returns null at capacity. Construction and backing allocation errors propagate. */
        template<typename T, typename... Args>
            requires std::is_trivially_destructible_v<T>
        T* Alloc(Args&&... args)
        {
            auto* result = m_Primary.Alloc<T>(std::forward<Args>(args)...);
            if (!result && sizeof(T) <= m_FallbackBytes)
            {
                if (!m_Fallback)
                    m_Fallback.emplace(m_FallbackBytes);
                result = m_Fallback->Alloc<T>(std::forward<Args>(args)...);
                if (result)
                    ++m_FallbackCount;
            }
            Account(result != nullptr);
            return result;
        }

        /** Supply only unresolved queue uses. Zero denotes no work.
         * A failed reset leaves all borrowers valid and counters are lifetime totals.
         */
        bool TryReset(bool cpuDone, std::span<const RHI::QueueToken> pending);
        size_t PeakBytes() const { return m_PeakBytes; }
        size_t FallbackCount() const { return m_FallbackCount; }
        size_t Exhaustions() const { return m_Exhaustions; }

    private:
        void Account(bool success);
        ArenaAllocator m_Primary;
        size_t m_FallbackBytes;
        std::optional<ArenaAllocator> m_Fallback;
        size_t m_PeakBytes = 0;
        size_t m_FallbackCount = 0;
        size_t m_Exhaustions = 0;
    };
}
