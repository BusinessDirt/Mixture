#pragma once

#include "Mixture/Render/RHI/Completion.hpp"

#include <cstddef>
#include <deque>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Mixture::RHI
{
    /** Move-only reservation on the application thread. The arena must outlive
     * unsubmitted slices. Destroying one abandons it without a GPU wait.
     */
    class UploadSlice
    {
    public:
        UploadSlice(const UploadSlice&) = delete;
        UploadSlice& operator=(const UploadSlice&) = delete;

        UploadSlice(UploadSlice&& other) noexcept
            : m_Offset(other.m_Offset), m_Dedicated(other.m_Dedicated),
              m_Status(std::exchange(other.m_Status, nullptr)) {}

        UploadSlice& operator=(UploadSlice&& other) noexcept
        {
            if (this != &other)
            {
                Abandon();
                m_Offset = other.m_Offset;
                m_Dedicated = other.m_Dedicated;
                m_Status = std::exchange(other.m_Status, nullptr);
            }
            return *this;
        }

        ~UploadSlice() { Abandon(); }

        size_t Offset() const { return m_Offset; }

        /** The caller must allocate and retain separate storage for this copy. */
        bool Dedicated() const { return m_Dedicated; }

        /** Transfer ownership to the upload queue after successful submission. */
        void Submit(QueueToken token)
        {
            if (!token.Value || token.Queue >= CompletionSet::Capacity)
                throw std::invalid_argument("Upload requires a valid submission token");
            if (!m_Dedicated)
            {
                if (!m_Status)
                    throw std::logic_error("Upload reservation already consumed");
                *m_Status = token;
                m_Status = nullptr;
            }
        }

    private:
        friend class UploadArena;
        UploadSlice(size_t offset, std::optional<QueueToken>* status)
            : m_Offset(offset), m_Dedicated(!status), m_Status(status) {}

        void Abandon() noexcept
        {
            if (m_Status)
                *m_Status = QueueToken{};
        }

        size_t m_Offset;
        bool m_Dedicated;
        std::optional<QueueToken>* m_Status;
    };

    /** Temporary pressure. Retry whole-asset preparation at a later boundary. */
    struct UploadBusy : std::runtime_error
    {
        /** Bytes already recorded by this preparation, excluding earlier jobs. */
        size_t StagedBytes;

        explicit UploadBusy(size_t stagedBytes = 0)
            : std::runtime_error("Dedicated staging capacity in use"), StagedBytes(stagedBytes)
        {
        }
    };

    /** FIFO staging ring for one upload stream. Only the application thread
     * reserves, submits and collects. The backend owns the mapped buffer.
     */
    class UploadArena
    {
    public:
        static constexpr size_t DefaultCapacity = 4 * 1024 * 1024;
        static constexpr size_t DedicatedCapacity = 16 * 1024 * 1024;

        explicit UploadArena(size_t capacity) : m_Capacity(capacity)
        {
            if (!capacity)
                throw std::invalid_argument("Empty upload arena");
        }

        UploadArena(const UploadArena&) = delete;
        UploadArena& operator=(const UploadArena&) = delete;

        /** Return a dedicated slice rather than stall if the ring cannot fit this copy.
         * Alignment may be a non-power-of-two texel block multiple.
         */
        UploadSlice Reserve(size_t bytes, size_t alignment)
        {
            if (!bytes || !alignment)
                throw std::invalid_argument("Upload size and alignment must be positive");
            const auto size = Align(bytes, alignment);
            while (!m_Ranges.empty() && m_Ranges.back().Abandoned())
                m_Ranges.pop_back();

            size_t offset = 0;
            if (!m_Ranges.empty())
            {
                const auto head = m_Ranges.front().Offset;
                const auto tail = m_Ranges.back().End;
                const auto limit = tail > head ? m_Capacity : head;
                offset = Align(tail, alignment);
                if (offset > limit || size > limit - offset)
                {
                    if (tail <= head || size > head)
                        return {0, nullptr};
                    offset = 0;
                }
            }
            else if (size > m_Capacity)
                return {0, nullptr};

            // Deque end insertions preserve pointers to all live reservations.
            auto& range = m_Ranges.emplace_back(offset, offset + size, std::nullopt);
            return {offset, &range.Status};
        }

        /** Reuse only storage whose sole GPU reader, the upload copy, has completed. */
        template<typename CompletionSource>
        void Collect(const CompletionSource& source)
        {
            while (!m_Ranges.empty())
            {
                const auto& status = m_Ranges.front().Status;
                if (!status)
                    return;
                if (status->Value)
                {
                    CompletionSet uses;
                    uses.Include(*status);
                    if (!source.IsComplete(uses))
                        return;
                }
                m_Ranges.pop_front();
            }
        }

    private:
        struct Range
        {
            size_t Offset, End;
            std::optional<QueueToken> Status; // empty = reserved, zero = abandoned
            bool Abandoned() const { return Status && !Status->Value; }
        };

        static size_t Align(size_t value, size_t alignment)
        {
            const auto remainder = value % alignment;
            const auto padding = remainder ? alignment - remainder : 0;
            if (value > std::numeric_limits<size_t>::max() - padding)
                throw std::overflow_error("Upload alignment overflow");
            return value + padding;
        }

        size_t m_Capacity;
        std::deque<Range> m_Ranges;
    };
}
