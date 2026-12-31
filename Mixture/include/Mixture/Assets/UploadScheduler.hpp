#pragma once

#include "Mixture/Render/RHI/UploadArena.hpp"

#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

namespace Mixture
{
    /** Per-boundary admission limits. Preparation is non-preemptive. */
    struct UploadBudget
    {
        static constexpr size_t Ring = RHI::UploadArena::DefaultCapacity;
        size_t Bytes = 16 * 1024 * 1024;
        size_t Outstanding = 32 * 1024 * 1024;
        size_t Dedicated = RHI::UploadArena::DedicatedCapacity;
        size_t Submissions = 1;
        size_t Candidates = 8;
        std::chrono::microseconds Preparation{2000};
    };

    struct UploadReport
    {
        size_t Bytes = 0, Outstanding = 0, Submissions = 0, Deferred = 0, Rejected = 0;
    };

    /** Application-thread only. Drop a result to cancel queued preparation.
     * Submitted batches retain prepared resources until their physical queue completes.
     */
    class UploadScheduler
    {
    public:
        using Commit = std::function<void()>;
        struct Result
        {
            bool Ready = false;
            Commit CommitReady;
        };

        /** Configure before first use. A zero submission token means synchronous host writes. */
        void SetBackend(std::function<bool()> available, std::function<RHI::QueueToken()> submit,
                        std::function<bool(const RHI::CompletionSet&)> complete);

        /** The returned result owns the nonthrowing publication action. Empty on rejection. */
        std::shared_ptr<Result> Enqueue(size_t bytes, std::function<Commit()> prepare);

        /** Poll completions and submit at most one batch without waiting for capacity. */
        UploadReport Pump(UploadBudget budget);

    private:
        struct Job
        {
            size_t Bytes;
            std::function<Commit()> Prepare;
            std::weak_ptr<Result> Ticket;
        };
        struct Batch
        {
            RHI::CompletionSet Uses;
            size_t Bytes = 0, Dedicated = 0;
            std::vector<std::shared_ptr<Result>> Results;
        };
        std::deque<Job> m_Queued;
        std::deque<Batch> m_InFlight;
        std::function<bool()> m_Available;
        std::function<RHI::QueueToken()> m_Submit;
        std::function<bool(const RHI::CompletionSet&)> m_Complete;
    };
}
