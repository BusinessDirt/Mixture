#pragma once

#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>

namespace Mixture
{
    /** Application-thread admission. The context must outlive this coordinator and its leases. */
    class FrameCoordinator
    {
    public:
        explicit FrameCoordinator(RHI::IGraphicsContext& context) : m_Context(context) {}

        /** Empty while GPU consumers remain. Device failure propagates to teardown. */
        std::optional<RHI::SlotLease> TryAdmit();

        /** Pump between probes. Returning false cancels without reserving storage. */
        std::optional<RHI::SlotLease> WaitForSlot(const std::function<bool()>& pump);

    private:
        RHI::IGraphicsContext& m_Context;
    };

    namespace Detail
    {
        inline std::optional<RHI::SlotLease> WaitForFrameSlot(FrameCoordinator& coordinator,
            const std::function<bool()>& pump, auto sleep)
        {
            using namespace std::chrono_literals;
            // Keep short retirements responsive and limit polling during GPU stalls.
            auto delay = 32us;
            for (;;)
            {
                if (auto slot = coordinator.TryAdmit())
                    return slot;
                if (!pump())
                    return std::nullopt;
                if (auto slot = coordinator.TryAdmit())
                    return slot;
                sleep(delay);
                delay = std::min(delay * 2, 1000us);
            }
        }
    }
}
