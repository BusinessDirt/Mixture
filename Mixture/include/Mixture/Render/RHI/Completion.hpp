#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace Mixture::RHI
{
    /** Device-local physical queue index and monotonically increasing submission value. */
    struct QueueToken
    {
        uint32_t Queue = 0;
        uint64_t Value = 0; // Zero denotes no work.
    };

    /** Last uses on a single device. Logical aliases share one physical index. */
    class CompletionSet
    {
    public:
        // At most one physical queue for each of graphics, compute, transfer and presentation.
        static constexpr uint32_t Capacity = 4;

        void Include(QueueToken token)
        {
            auto& value = m_Values.at(token.Queue);
            if (value < token.Value)
                value = token.Value;
        }

        uint64_t Value(uint32_t queue) const { return m_Values.at(queue); }
        bool Empty() const { return m_Values == decltype(m_Values){}; }

    private:
        std::array<uint64_t, Capacity> m_Values{};
    };

    /** Submission is serialized by the backend. GPU callbacks may signal concurrently. */
    class CompletionFrontier
    {
    public:
        /** Publish only after the native submission accepts work. Rejection must throw. */
        template<typename SubmitNative>
        QueueToken Submit(uint32_t queue, SubmitNative&& submitNative)
        {
            CheckActive();
            auto& value = m_Submitted.at(queue);
            if (value == std::numeric_limits<uint64_t>::max())
                throw std::overflow_error("GPU submission counter exhausted");
            const QueueToken token{queue, value + 1};
            submitNative(token);
            value = token.Value;
            return token;
        }

        /** Query on the submission thread or under the native submission lock. */
        bool HasSubmitted(QueueToken token) const
        {
            CheckActive();
            return token.Value && token.Queue < m_Submitted.size() && token.Value <= m_Submitted[token.Queue];
        }

        /** Report ordered GPU completion. Late callbacks must never move the frontier back. */
        void Signal(QueueToken token)
        {
            auto& completed = m_Completed.at(token.Queue);
            auto previous = completed.load();
            while (previous < token.Value && !completed.compare_exchange_weak(previous, token.Value))
            {
            }
        }

        /** Throws on device loss so an unsignaled dependency cannot be waited on indefinitely. */
        bool IsComplete(const CompletionSet& required) const
        {
            CheckActive();
            for (uint32_t i = 0; i < CompletionSet::Capacity; ++i)
                if (m_Completed[i].load() < required.Value(i))
                    return false;
            return true;
        }

        /** On callback-based queues, finish already accepted work before surfacing a failed callback. */
        template<typename DrainNative>
        void Drain(DrainNative&& drainNative) const
        {
            drainNative();
            CheckActive();
        }

        void Cancel() noexcept { m_Cancelled.store(true); }

        void CheckActive() const
        {
            if (m_Cancelled.load())
                throw std::runtime_error("GPU completion tracking cancelled after device failure");
        }

    private:
        std::array<uint64_t, CompletionSet::Capacity> m_Submitted{};
        std::array<std::atomic<uint64_t>, CompletionSet::Capacity> m_Completed{};
        std::atomic<bool> m_Cancelled{false};
    };
}
