#include "mxpch.hpp"
#include "Mixture/Core/FrameCoordinator.hpp"

#include <chrono>
#include <thread>

namespace Mixture
{
    std::optional<RHI::SlotLease> FrameCoordinator::TryAdmit()
    {
        return m_Context.TryAdmit();
    }

    std::optional<RHI::SlotLease> FrameCoordinator::WaitForSlot(const std::function<bool()>& pump)
    {
        for (;;)
        {
            if (auto slot = TryAdmit())
                return slot;
            if (!pump())
                return std::nullopt;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}
