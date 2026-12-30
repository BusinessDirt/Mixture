#pragma once

#include "Mixture/Render/RHI/IGraphicsContext.hpp"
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
}
