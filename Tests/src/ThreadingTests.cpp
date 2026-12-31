#include "Mixture/Assets/AssetExecutor.hpp"
#include "Mixture/Core/Threading/FlecsTasks.hpp"
#include <flecs.h>

#include <gtest/gtest.h>
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include <array>
#include <exception>
#include <future>
#include <latch>
#include <stdexcept>
#include <vector>
#include <atomic>
#include <thread>
#include <chrono>

namespace Mixture::Tests
{

	class TaskSystemTests : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			TaskSystem::Init(2); // Use 2 threads for testing
		}

		void TearDown() override
		{
			TaskSystem::Shutdown();
		}
	};

	TEST_F(TaskSystemTests, SimpleSubmission)
	{
		std::atomic<bool> executed = false;

		TaskSystem::Submit([&]()
						   { executed = true; });

		// Wait a bit for execution
		int timeout = 100;
		while (!executed && timeout-- > 0)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}

		EXPECT_TRUE(executed);
	}

	TEST_F(TaskSystemTests, FutureResult)
	{
		auto future = TaskSystem::SubmitFuture([]()
											   { return 42; });

		// This should block until ready
		int result = future.get();
		EXPECT_EQ(result, 42);
	}

	TEST_F(TaskSystemTests, MultipleTasks)
	{
		const int count = 100;
		std::atomic<int> counter = 0;

		for (int i = 0; i < count; ++i)
		{
			TaskSystem::Submit([&]()
							   { counter++; });
		}

		// Wait
		int timeout = 500; // 5 seconds max
		while (counter < count && timeout-- > 0)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}

		EXPECT_EQ(counter, count);
	}

	TEST_F(TaskSystemTests, ThreadCheck)
	{
		std::thread::id mainThreadId = std::this_thread::get_id();

		auto future = TaskSystem::SubmitFuture([mainThreadId]()
											   { return std::this_thread::get_id() != mainThreadId; });

		EXPECT_TRUE(future.get());
	}

	TEST_F(TaskSystemTests, LifecycleIsIdempotent)
	{
		ASSERT_TRUE(TaskSystem::IsInitialized());

		TaskSystem::Init(2);
		EXPECT_TRUE(TaskSystem::IsInitialized());

		TaskSystem::Shutdown();
		EXPECT_FALSE(TaskSystem::IsInitialized());

		TaskSystem::Shutdown();
		TaskSystem::Init(2);
		EXPECT_TRUE(TaskSystem::IsInitialized());
	}

	TEST_F(TaskSystemTests, ShutdownDrainsAcceptedTasks)
	{
		TaskSystem::Shutdown();
		TaskSystem::Init(1);

		std::promise<void> releaseWorker;
		std::shared_future<void> release = releaseWorker.get_future().share();
		std::atomic<int> completed = 0;
		TaskSystem::Submit([release, &completed]()
						   {
            release.wait();
            ++completed; });
		for (int i = 0; i < 32; ++i)
			TaskSystem::Submit([&completed]()
							   { ++completed; });

		std::thread shutdownThread([]()
								   { TaskSystem::Shutdown(); });
		while (TaskSystem::IsInitialized())
			std::this_thread::yield();
		releaseWorker.set_value();
		shutdownThread.join();

		EXPECT_EQ(completed, 33);
	}

	TEST_F(TaskSystemTests, ShutdownResolvesEveryAcceptedFuture)
	{
		std::vector<std::future<int>> futures;
		for (int value = 0; value < 64; ++value)
			futures.push_back(TaskSystem::SubmitFuture([value]()
													   { return value * 2; }));

		TaskSystem::Shutdown();

		for (int value = 0; value < 64; ++value)
		{
			EXPECT_EQ(futures[value].wait_for(std::chrono::seconds(0)), std::future_status::ready);
			EXPECT_EQ(futures[value].get(), value * 2);
		}
	}

	TEST_F(TaskSystemTests, SubmissionWhileStoppedIsRejected)
	{
		TaskSystem::Shutdown();
		EXPECT_THROW(TaskSystem::Submit([]() {}), std::runtime_error);
		EXPECT_THROW(TaskSystem::SubmitFuture([]()
											  { return 42; }),
					 std::runtime_error);
	}

    TEST_F(TaskSystemTests, DiamondRunsOnce)
    {
        std::promise<void> release;
        std::atomic<int> parents = 0;
        std::atomic<int> children = 0;
        const std::array root{TaskSystem::Submit([&] { release.get_future().wait(); }, Priority::Normal)};
        auto parent = [&] { ++parents; };
        const std::array branches{
            TaskSystem::Submit(parent, Priority::Normal, root),
            TaskSystem::Submit(parent, Priority::Normal, root)};
        auto child = TaskSystem::Submit([&]
        {
            EXPECT_EQ(parents.load(), 2);
            ++children;
        }, Priority::Critical, branches);

        release.set_value();
        EXPECT_EQ(TaskSystem::Join(child).Status, JobStatus::Completed);
        EXPECT_EQ(TaskSystem::Join(child).Status, JobStatus::Completed);
        EXPECT_EQ(children.load(), 1);
    }

    TEST_F(TaskSystemTests, SaturatedQueue)
    {
        TaskSystem::Shutdown();
        TaskSystem::Init(1);
        std::promise<void> release;
        auto blocker = TaskSystem::SubmitFuture([&] { release.get_future().wait(); });
        std::atomic<int> normalRuns = 0;
        for (size_t i = 1; i < TaskSystem::NormalCapacity; ++i)
            TaskSystem::Submit([&] { ++normalRuns; });

        const std::array rejected{TaskSystem::Submit([] { FAIL(); }, Priority::Normal)};
        auto group = TaskSystem::Submit([] { FAIL(); }, Priority::Critical, rejected);
        auto reserved = TaskSystem::Submit([&] { EXPECT_EQ(normalRuns.load(), 0); }, Priority::Critical);
        release.set_value();
        blocker.get();

        EXPECT_EQ(TaskSystem::Join(rejected.front()).Status, JobStatus::Rejected);
        EXPECT_EQ(TaskSystem::Join(group).Status, JobStatus::Cancelled);
        EXPECT_EQ(TaskSystem::Join(reserved).Status, JobStatus::Completed);
        TaskSystem::Shutdown();
        EXPECT_EQ(static_cast<size_t>(normalRuns.load()), TaskSystem::NormalCapacity - 1);
    }

    TEST_F(TaskSystemTests, BackgroundLeavesLaneAvailable)
    {
        std::latch started(1);
        std::latch release(1);
        std::atomic<bool> secondRan = false;
        auto first = TaskSystem::Submit([&]
        {
            started.count_down();
            release.wait();
        }, Priority::Background);
        started.wait();
        auto second = TaskSystem::Submit([&] { secondRan = true; }, Priority::Background);
        auto foreground = TaskSystem::SubmitFuture([&] { return secondRan.load(); });
        EXPECT_FALSE(foreground.get());
        release.count_down();
        EXPECT_EQ(TaskSystem::Join(first).Status, JobStatus::Completed);
        EXPECT_EQ(TaskSystem::Join(second).Status, JobStatus::Completed);
        EXPECT_TRUE(secondRan.load());
    }

    TEST_F(TaskSystemTests, ShutdownRace)
    {
        std::atomic<int> executed = 0;
        std::vector<std::future<int>> accepted;
        auto submit = [&] { accepted.push_back(TaskSystem::SubmitFuture([&] { return ++executed; })); };
        submit();
        std::latch start(2);
        std::thread shutdown([&]
        {
            start.arrive_and_wait();
            TaskSystem::Shutdown();
        });
        start.arrive_and_wait();
        for (int i = 0; i < 256; ++i)
        {
            try
            {
                submit();
            }
            catch (const std::runtime_error&)
            {
                break;
            }
        }
        shutdown.join();
        EXPECT_EQ(static_cast<size_t>(executed.load()), accepted.size());
        for (auto& future : accepted)
        {
            ASSERT_EQ(future.wait_for(std::chrono::seconds(0)), std::future_status::ready);
            EXPECT_GT(future.get(), 0);
        }
    }

    TEST_F(TaskSystemTests, WorkerJoinsReadyDependencyWithOneLane)
    {
        TaskSystem::Shutdown();
        TaskSystem::Init(1);
        auto result = TaskSystem::SubmitFuture([]
        {
            auto child = TaskSystem::Submit([] {}, Priority::Background);
            return TaskSystem::Join(child);
        });
        EXPECT_EQ(result.get().Status, JobStatus::Completed);
    }

    TEST_F(TaskSystemTests, WorkerJoinSkipsUnrelatedCriticalWaiter)
    {
        TaskSystem::Shutdown();
        TaskSystem::Init(1);
        std::latch ready(1);
        JobToken b;
        auto a = TaskSystem::Submit([&]
        {
            ready.wait();
            EXPECT_EQ(TaskSystem::Join(b).Status, JobStatus::Completed);
        }, Priority::Critical);
        auto c = TaskSystem::Submit([&]
        {
            EXPECT_EQ(TaskSystem::Join(a).Status, JobStatus::Completed);
        }, Priority::Critical);
        const std::array prerequisite{TaskSystem::Submit([] {}, Priority::Normal)};
        b = TaskSystem::Submit([] {}, Priority::Normal, prerequisite);
        ready.count_down();
        EXPECT_EQ(TaskSystem::Join(c).Status, JobStatus::Completed);
    }

    TEST_F(TaskSystemTests, WorkerJoinMakesProgressWhenBackgroundIsFull)
    {
        std::latch started(1);
        std::latch release(1);
        auto busy = TaskSystem::Submit([&]
        {
            started.count_down();
            release.wait();
        }, Priority::Background);
        started.wait();
        auto waiter = TaskSystem::Submit([&]
        {
            auto child = TaskSystem::Submit([] {}, Priority::Background);
            EXPECT_EQ(TaskSystem::Join(child).Status, JobStatus::Completed);
            release.count_down();
        }, Priority::Critical);
        EXPECT_EQ(TaskSystem::Join(waiter).Status, JobStatus::Completed);
        EXPECT_EQ(TaskSystem::Join(busy).Status, JobStatus::Completed);
    }

    TEST_F(TaskSystemTests, FailureCancelsDescendants)
    {
        const std::array failed{TaskSystem::Submit([] { throw std::runtime_error("failed"); }, Priority::Normal)};
        const std::array cancelled{TaskSystem::Submit([] { FAIL(); }, Priority::Normal, failed)};
        auto leaf = TaskSystem::Submit([] { FAIL(); }, Priority::Normal, cancelled);
        EXPECT_EQ(TaskSystem::Join(leaf).Status, JobStatus::Cancelled);
        auto result = TaskSystem::Join(failed.front());
        EXPECT_EQ(result.Status, JobStatus::Failed);
        ASSERT_TRUE(result.Error);
        EXPECT_THROW(std::rethrow_exception(result.Error), std::runtime_error);
    }

} // namespace Mixture::Tests

namespace Mixture::Tests
{
    namespace
    {
        struct Counter { int Value; };

        int RunCounters(int expectedStages, const std::array<std::thread::id, 2>* pool = nullptr)
        {
            flecs::world world;
            std::atomic<int> stages = 0;
            world.system<Counter>().multi_threaded().each([&](flecs::entity e, Counter& counter)
            {
                const int stage = e.world().get_stage_id();
                if (stage && pool)
                {
                    const auto current = std::this_thread::get_id();
                    EXPECT_TRUE(current == pool->front() || current == pool->back());
                }
                stages |= 1 << stage;
                ++counter.Value;
            });
            for (int i = 0; i < 16; ++i)
                world.entity().set<Counter>({i});
            FlecsTasks::Progress(world, 0.01f);
            EXPECT_EQ(stages.load(), expectedStages);
            int sum = 0;
            world.each([&](Counter& counter) { sum += counter.Value; });
            return sum;
        }
    }

    TEST_F(TaskSystemTests, OneLane)
    {
        FlecsTasks::Install();
        const int staged = RunCounters(3);
        EXPECT_EQ(staged, 136);
        TaskSystem::Shutdown();
        TaskSystem::Init(1);
        EXPECT_EQ(RunCounters(1), staged);
    }

    TEST_F(TaskSystemTests, SaturatedWorld)
    {
        FlecsTasks::Install();
        std::latch occupied(2), release(1);
        std::array<std::thread::id, 2> pool;
        std::array<JobToken, 2> jobs;
        for (size_t i = 0; i < jobs.size(); ++i)
        {
            jobs[i] = TaskSystem::Submit([&, i]
            {
                pool[i] = std::this_thread::get_id();
                occupied.count_down();
                release.wait();
            }, Priority::Normal);
        }
        occupied.wait();
        EXPECT_EQ(RunCounters(1), 136);
        release.count_down();
        for (const auto& job : jobs)
            TaskSystem::Join(job);
        EXPECT_EQ(RunCounters(3, &pool), 136);
    }

    TEST_F(TaskSystemTests, TwoWorlds)
    {
        FlecsTasks::Install();
        flecs::world first, second;
        std::latch entered(1), requested(1);
        std::atomic<bool> finished = false;
        first.system().run([&](flecs::iter&)
        {
            entered.count_down();
            requested.wait();
            finished = true;
        });
        bool secondRan = false;
        second.system().run([&](flecs::iter&)
        {
            EXPECT_TRUE(finished.load());
            secondRan = true;
        });
        auto other = std::async(std::launch::async, [&]
        {
            entered.wait();
            requested.count_down();
            FlecsTasks::Progress(second, 0.01f);
        });
        FlecsTasks::Progress(first, 0.01f);
        other.get();
        EXPECT_TRUE(finished.load());
        EXPECT_TRUE(secondRan);
    }

    TEST_F(TaskSystemTests, Teardown)
    {
        FlecsTasks::Install();
        const auto hooks = ecs_os_get_api();
        {
            flecs::world world;
            FlecsTasks::Progress(world, 0.01f);
            EXPECT_EQ(ecs_os_get_api().task_new_, hooks.task_new_);
        }
        TaskSystem::Shutdown();
        EXPECT_EQ(RunCounters(1), 136);
        int value = 0;
        auto task = ecs_os_task_new(+[](void* arg) -> void*
        {
            ++*static_cast<int*>(arg);
            return nullptr;
        }, &value);
        ecs_os_task_join(task);
        EXPECT_EQ(value, 1);
    }
}

namespace Mixture::Tests
{
    TEST_F(TaskSystemTests, SlowDecode)
    {
        auto io = IAssetExecutor::Create();
        std::promise<void> started, release, second;
        ASSERT_TRUE(io->Submit([&]
        {
            EXPECT_TRUE(io->ScheduleDecode([&]
            {
                started.set_value();
                release.get_future().wait();
            }, 1));
        }));
        EXPECT_EQ(started.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
        EXPECT_TRUE(io->Submit([&] { second.set_value(); }));
        EXPECT_EQ(second.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
        release.set_value();
        io->Shutdown();
        io->WaitForDecodes();
    }
}
