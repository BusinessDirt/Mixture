#include "mxpch.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Mixture
{
    namespace
    {
        using Group = Detail::JobGroup;
        using Clock = std::chrono::steady_clock;

        // Intrusive FIFO makes promotion infallible once the dependency edges are accepted.
        struct Queue
        {
            Ref<Group> Head;
            Group* Tail = nullptr;

            void Push(const Ref<Group>& group)
            {
                group->ReadyAt = Clock::now();
                (Tail ? Tail->Next : Head) = group;
                Tail = group.get();
            }

            Ref<Group> Pop(Group* previous = nullptr)
            {
                auto& link = previous ? previous->Next : Head;
                auto group = std::move(link);
                link = std::move(group->Next);
                if (!link)
                    Tail = previous;
                group->Result.QueueDelay = Clock::now() - group->ReadyAt;
                return group;
            }
        };

        constexpr size_t External = SIZE_MAX;
        constexpr size_t CriticalReserve = 64;
        constexpr auto BackgroundAge = std::chrono::milliseconds(16);
        thread_local size_t s_Worker = External;
        thread_local bool s_Background = false;

        struct Scheduler
        {
            std::mutex Mutex;
            std::condition_variable Changed;
            std::atomic<bool> Running = false;
            bool Stopping = false;
            std::vector<std::thread> Threads;
            std::vector<std::array<Queue, 3>> Lanes;
            Queue Reserved;
            size_t NextLane = 0;
            size_t Outstanding = 0;
            size_t Background = 0;

            // One search at a time under Mutex. Each outstanding node enters the stack
            // at most once, so helping cannot allocate or recurse through a deep diamond.
            std::array<Group*, TaskSystem::NormalCapacity + CriticalReserve> SearchStack{};
            uint64_t Search = 0;

            bool LeadsTo(Group* candidate, const Group* target)
            {
                size_t count = 0;
                SearchStack[count++] = candidate;
                while (count)
                {
                    auto* node = SearchStack[--count];
                    if (node == target)
                        return true;
                    for (const auto& child : node->Children)
                    {
                        if (child->LastSearch != Search)
                        {
                            child->LastSearch = Search;
                            SearchStack[count++] = child.get();
                        }
                    }
                }
                return false;
            }

            Ref<Group> TakePrerequisite(const Group* target)
            {
                // An unrelated ready callback could join the suspended caller. Only
                // descend into its wait chain, lending it this lane even at the
                // background limit to avoid priority inversion.
                ++Search;
                for (auto& lane : Lanes)
                {
                    for (auto& queue : lane)
                    {
                        Group* previous = nullptr;
                        for (auto* node = queue.Head.get(); node; node = node->Next.get())
                        {
                            if (LeadsTo(node, target))
                                return queue.Pop(previous);
                            previous = node;
                        }
                    }
                }
                return {};
            }

            void Enqueue(const Ref<Group>& group)
            {
                const size_t lane = s_Worker == External ? NextLane++ % Lanes.size() : s_Worker;
                Lanes[lane][static_cast<size_t>(group->Level)].Push(group);
            }

            Ref<Group> Take()
            {
                if (Reserved.Head)
                    return Reserved.Pop();

                const bool allowBackground = s_Background || Background < std::max<size_t>(1, Lanes.size() / 2);
                Queue* oldest = nullptr;
                if (allowBackground)
                {
                    for (auto& lane : Lanes)
                    {
                        auto& queue = lane[static_cast<size_t>(Priority::Background)];
                        if (queue.Head && (!oldest || queue.Head->ReadyAt < oldest->Head->ReadyAt))
                            oldest = &queue;
                    }
                    if (oldest && Clock::now() - oldest->Head->ReadyAt >= BackgroundAge)
                        return oldest->Pop();
                }

                for (auto level : {Priority::Critical, Priority::Normal, Priority::Background})
                {
                    if (level == Priority::Background && !allowBackground)
                        break;
                    // Prefer local work at equal priority, then steal from another lane.
                    for (size_t offset = 0; offset < Lanes.size(); ++offset)
                    {
                        auto& queue = Lanes[(s_Worker + offset) % Lanes.size()][static_cast<size_t>(level)];
                        if (queue.Head)
                            return queue.Pop();
                    }
                }
                return {};
            }

            void Execute(std::unique_lock<std::mutex>& lock, Ref<Group> group)
            {
                const bool previous = std::exchange(s_Background, s_Background || group->Level == Priority::Background);
                if (s_Background && !previous)
                    ++Background;
                lock.unlock();
                group->Run();
                lock.lock();
                if (s_Background && !previous)
                    --Background;
                s_Background = previous;

                auto& result = group->Result;
                result.Status = group->Cancelled ? JobStatus::Cancelled :
                    (result.Error ? JobStatus::Failed : JobStatus::Completed);
                for (const auto& child : group->Children)
                {
                    child->Cancelled |= result.Status != JobStatus::Completed;
                    if (--child->Remaining == 0)
                        Enqueue(child);
                }
                --Outstanding;
                lock.unlock();
                Changed.notify_all();
                std::vector<Ref<Group>>{}.swap(group->Children);
                group.reset();
                lock.lock();
            }

            void Work(size_t index)
            {
                s_Worker = index;
                Opal::LogRegistry::SetThreadName("Worker Thread " + std::to_string(index));
                std::unique_lock lock(Mutex);
                while (Running || Outstanding)
                {
                    if (auto group = Take())
                        Execute(lock, std::move(group));
                    else
                        Changed.wait(lock);
                }
            }

            void Stop(std::unique_lock<std::mutex>& lock)
            {
                Stopping = true;
                Running = false;
                lock.unlock();
                Changed.notify_all();
                for (auto& thread : Threads)
                    thread.join();
                lock.lock();
                Threads.clear();
                Lanes.clear();
                Stopping = false;
                Changed.notify_all();
            }
        };

        Scheduler s_Scheduler;
    }

    void TaskSystem::Init(uint32_t threadCount)
    {
        std::unique_lock lock(s_Scheduler.Mutex);
        s_Scheduler.Changed.wait(lock, [] { return !s_Scheduler.Stopping; });
        if (s_Scheduler.Running)
            return;
        if (!threadCount)
            threadCount = std::max(2u, std::thread::hardware_concurrency()) - 1;

        s_Scheduler.Lanes.resize(threadCount);
        try
        {
            for (size_t i = 0; i < threadCount; ++i)
                s_Scheduler.Threads.emplace_back([i] { s_Scheduler.Work(i); });
            s_Scheduler.Running = true;
        }
        catch (...)
        {
            s_Scheduler.Stop(lock);
            throw;
        }
    }

    void TaskSystem::Shutdown()
    {
        std::unique_lock lock(s_Scheduler.Mutex);
        s_Scheduler.Changed.wait(lock, [] { return !s_Scheduler.Stopping; });
        if (s_Scheduler.Running)
            s_Scheduler.Stop(lock);
    }

    auto TaskSystem::IsInitialized() -> bool
    {
        return s_Scheduler.Running.load();
    }

    void TaskSystem::Submit(Job task)
    {
        auto token = Submit([task = std::move(task)]
        {
            try
            {
                task();
            }
            catch (const std::exception& e)
            {
                OPAL_ERROR("Core/Threading", "Task threw exception: {}", e.what());
            }
            catch (...)
            {
                OPAL_ERROR("Core/Threading", "Task threw unknown exception!");
            }
        }, Priority::Normal);
        if (!token.m_Group)
            throw std::runtime_error("TaskSystem is stopped or at capacity");
    }

    JobToken TaskSystem::Submit(Job job, Priority priority, std::span<const JobToken> parents)
    {
        auto group = CreateRef<Group>();
        group->Callback = std::move(job);
        group->Level = priority;
        {
            std::scoped_lock lock(s_Scheduler.Mutex);
            const size_t limit = NormalCapacity + (priority == Priority::Critical ? CriticalReserve : 0);
            if (!s_Scheduler.Running || s_Scheduler.Outstanding >= limit || !group->Callback ||
                static_cast<size_t>(priority) > static_cast<size_t>(Priority::Background))
                return {};
            Group::Attach(group, parents);
            ++s_Scheduler.Outstanding;
            if (!group->Remaining)
                s_Scheduler.Enqueue(group);
        }
        s_Scheduler.Changed.notify_all();
        JobToken token;
        token.m_Group = std::move(group);
        return token;
    }

    bool TaskSystem::TryReserveWorker(Job job, JobToken& token)
    {
        auto group = CreateRef<Group>();
        group->Callback = std::move(job);
        group->Level = Priority::Critical;
        {
            std::scoped_lock lock(s_Scheduler.Mutex);
            // Count even blocked jobs against capacity. Dispatch ahead of all queued
            // work so later submissions cannot take the guaranteed lane.
            if (!s_Scheduler.Running || s_Worker != External || s_Scheduler.Lanes.size() < 2 ||
                s_Scheduler.Outstanding >= s_Scheduler.Lanes.size() ||
                s_Scheduler.Outstanding >= NormalCapacity + CriticalReserve)
                return false;
            ++s_Scheduler.Outstanding;
            s_Scheduler.Reserved.Push(group);
            token.m_Group = std::move(group);
        }
        s_Scheduler.Changed.notify_all();
        return true;
    }

    JobResult TaskSystem::Join(const JobToken& token)
    {
        const auto group = token.m_Group;
        if (!group)
        {
            JobResult rejected;
            rejected.Status = JobStatus::Rejected;
            return rejected;
        }

        const auto start = Clock::now();
        std::unique_lock lock(s_Scheduler.Mutex);
        while (group->Result.Status == JobStatus::Pending)
        {
            if (s_Worker != External)
            {
                if (auto ready = s_Scheduler.TakePrerequisite(group.get()))
                {
                    s_Scheduler.Execute(lock, std::move(ready));
                    continue;
                }
            }
            s_Scheduler.Changed.wait(lock);
        }
        auto result = group->Result;
        result.JoinTime = Clock::now() - start;
        return result;
    }
} // namespace Mixture
