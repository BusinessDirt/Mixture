#pragma once

/**
 * @file TaskSystem.hpp
 * @brief Simple task system for executing code on background threads.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Core/Threading/JobGroup.hpp"

#include <cstddef>
#include <functional>
#include <future>

namespace Mixture
{
	/**
	 * @brief A system to manage background worker threads.
	 */
	class TaskSystem
	{
	public:
		/**
		 * @brief Initializes the task system with a specific number of threads.
		 *
		 * @param threadCount Number of threads. 0 means hardware concurrency - 1.
		 */
		static void Init(uint32_t threadCount = 0);

		/**
		 * @brief Shuts down the task system after draining all accepted tasks.
		 */
		static void Shutdown();

		/** @brief Returns whether worker threads are currently owned by the service. */
		static bool IsInitialized();

		/**
		 * @brief Submits a task to be executed asynchronously.
		 *
		 * @param task The function to execute.
		 * @throws std::runtime_error If stopped or the admission limit is reached.
		 */
		static void Submit(std::function<void()> task);

        /** Maximum outstanding normal/background work, including blocked and running jobs. */
        static constexpr size_t NormalCapacity = 1024;

        /** Submit from any thread. Workers run the owned callback once after all parents succeed.
         *  Stopped or saturated submissions return a rejected token. Parent failure cancels
         *  execution after all accepted parents settle. The dependency span is borrowed only here.
         */
        static JobToken Submit(Job job, Priority priority, std::span<const JobToken> parents = {});

        /** Wait for completion on any thread. Workers help only the target and its ready prerequisites. Keep joins acyclic
         *  and never join a descendant that depends on the caller. Failures retain their exception.
         */
        static JobResult Join(const JobToken& token);

		/**
		 * @brief Submits a task and returns a future to wait for the result.
		 *
		 * @tparam F Function type.
		 * @tparam Args Argument types.
		 * @param f Function to execute.
		 * @param args Arguments.
		 * @return std::future<Result> The future result.
		 */
		template <typename F, typename... Args>
		static auto SubmitFuture(F&& f, Args&&... args)
			-> std::future<typename std::invoke_result<F, Args...>::type>
		{
			using ReturnType = typename std::invoke_result<F, Args...>::type;

			auto task = std::make_shared<std::packaged_task<ReturnType()>>(
				std::bind(std::forward<F>(f), std::forward<Args>(args)...));

			std::future<ReturnType> res = task->get_future();

			Submit([task]()
				   { (*task)(); });

			return res;
		}
    private:
        friend class FlecsTasks;
        static bool TryReserveWorker(Job job, JobToken& token);
    };
} // namespace Mixture
