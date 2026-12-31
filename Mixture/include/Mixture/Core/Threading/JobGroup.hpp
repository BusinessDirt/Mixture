#pragma once

#include "Mixture/Core/Base.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <span>
#include <vector>

namespace Mixture
{
    using Job = std::function<void()>;

    enum class Priority { Critical, Normal, Background };
    enum class JobStatus { Pending, Completed, Failed, Rejected, Cancelled };

    /** QueueDelay starts when all dependencies finish. JoinTime measures this caller's wait, including help. */
    struct JobResult
    {
        JobStatus Status = JobStatus::Pending;
        std::exception_ptr Error;
        std::chrono::nanoseconds QueueDelay{};
        std::chrono::nanoseconds JoinTime{};
    };

    namespace Detail
    {
        struct JobGroup;
    }

    /** Shared completion handle. Dropping the last handle never cancels accepted work.
     *  A default token represents a rejected submission.
     */
    class JobToken
    {
    public:
        /** True when the scheduler took responsibility for this job. */
        bool Accepted() const noexcept { return bool(m_Group); }

    private:
        friend class TaskSystem;
        friend struct Detail::JobGroup;
        Ref<Detail::JobGroup> m_Group;
    };

    namespace Detail
    {
        // Dependency links own pending children. The scheduler mutex protects links and counters.
        struct JobGroup
        {
            Job Callback;
            Priority Level;
            JobResult Result;
            std::chrono::steady_clock::time_point ReadyAt;
            Ref<JobGroup> Next;
            std::vector<Ref<JobGroup>> Children;
            size_t Remaining = 0;
            uint64_t LastSearch = 0;
            bool Cancelled = false;

            static void Attach(const Ref<JobGroup>& child, std::span<const JobToken> parents);
            void Run();
        };
    }
} // namespace Mixture
