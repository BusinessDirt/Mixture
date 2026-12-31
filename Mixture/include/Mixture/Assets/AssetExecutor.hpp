#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <functional>
#include <memory>

namespace Mixture
{
	/** Serial asset work. Implementations must reject submissions after shutdown
	 * begins and finish all accepted jobs before Shutdown returns. */
	class IAssetExecutor
	{
	public:
		using Job = std::function<void()>;
		virtual ~IAssetExecutor() = default;
		virtual bool Submit(Job job) = 0;
		virtual void WaitForIdle() = 0;
		virtual void Shutdown() = 0;

		static std::unique_ptr<IAssetExecutor> Create();

        /** From a read callback, transfer CPU work to TaskSystem. Zero priority is
         * background. Standalone tools without TaskSystem decode on the reader.
         * False means no callback will run. */
        bool ScheduleDecode(Job job, uint32_t priority);
        /** Drain after closing or draining reads, before destroying this executor. */
        void WaitForDecodes();

    private:
        void FinishDecode();
        std::mutex m_DecodeMutex;
        std::condition_variable m_Drained;
        size_t m_Decoding = 0;
	};
} // namespace Mixture
