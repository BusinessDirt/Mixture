#include "mxpch.hpp"
#include "Mixture/Assets/AssetExecutor.hpp"

#include "Mixture/Core/Threading/TaskSystem.hpp"
#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>

namespace Mixture
{
	namespace
	{
		class ThreadAssetExecutor final : public IAssetExecutor
		{
		public:
			ThreadAssetExecutor() : m_Worker([this]() -> void
											 { Run(); }) {}

			~ThreadAssetExecutor() override
			{
				Shutdown();
                WaitForDecodes();
			}

			auto Submit(Job job) -> bool override
			{
				{
					std::scoped_lock lock(m_Mutex);
					if (m_Stopping || !job || m_Jobs.size() >= 256)
						return false;
					m_Jobs.push(std::move(job));
				}
				m_Ready.notify_one();
				return true;
			}

			void WaitForIdle() override
			{
				std::unique_lock lock(m_Mutex);
				m_Idle.wait(lock, [this]() -> bool
							{ return !m_Active && m_Jobs.empty(); });
			}

			void Shutdown() override
			{
				{
					std::scoped_lock lock(m_Mutex);
					m_Stopping = true;
				}
				m_Ready.notify_one();
				if (m_Worker.joinable())
					m_Worker.join();
			}

		private:
			void Run()
			{
				Opal::LogRegistry::SetThreadName("I/O Thread");
				std::unique_lock lock(m_Mutex);
				for (;;)
				{
					m_Ready.wait(lock, [this]() -> bool
								 { return m_Stopping || !m_Jobs.empty(); });
					if (m_Jobs.empty())
						return;
					m_Active = true;
					auto job = std::move(m_Jobs.front());
					m_Jobs.pop();
					lock.unlock();
					try
					{
						job();
					}
					catch (...)
					{
						OPAL_ERROR("AssetManager", "Unhandled asset executor exception");
					}
					job = {};
					lock.lock();
					m_Active = false;
					if (m_Jobs.empty())
						m_Idle.notify_all();
				}
			}

			std::mutex m_Mutex;
			std::condition_variable m_Ready, m_Idle;
			std::queue<Job> m_Jobs;
			bool m_Active = false;
			bool m_Stopping = false;
			std::thread m_Worker;
		};
	} // namespace

    bool IAssetExecutor::ScheduleDecode(Job job, uint32_t priority)
    {
        if (!job)
            return false;
        if (!TaskSystem::IsInitialized())
        {
            job();
            return true;
        }
        {
            std::scoped_lock lock(m_DecodeMutex);
            ++m_Decoding;
        }
        try
        {
            auto token = TaskSystem::Submit([this, job = std::move(job)]() mutable
            {
                try { job(); }
                catch (...) { FinishDecode(); throw; }
                job = {};
                FinishDecode();
            }, priority ? Priority::Normal : Priority::Background);
            if (token.Accepted())
                return true;
        }
        catch (...)
        {
            FinishDecode();
            throw;
        }
        FinishDecode();
        return false;
    }

    void IAssetExecutor::FinishDecode()
    {
        std::scoped_lock lock(m_DecodeMutex);
        if (--m_Decoding == 0)
            m_Drained.notify_all();
    }

    void IAssetExecutor::WaitForDecodes()
    {
        std::unique_lock lock(m_DecodeMutex);
        m_Drained.wait(lock, [this] { return m_Decoding == 0; });
    }

    auto IAssetExecutor::Create() -> std::unique_ptr<IAssetExecutor>
	{
		return std::make_unique<ThreadAssetExecutor>();
	}
} // namespace Mixture
