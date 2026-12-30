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
        return Detail::WaitForFrameSlot(*this, pump, [](auto delay) { std::this_thread::sleep_for(delay); });
    }
}
