#include "mxpch.hpp"
#include "Mixture/Core/FrameClock.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Mixture
{
    TickBatch FrameClock::Advance(double seconds)
    {
        if (m_Paused)
            return {.count = std::exchange(m_Step, false) ? 1u : 0u, .alpha = 1};
        if (std::exchange(m_Rebase, false))
            return {.alpha = 1};
        if (seconds < 0 || !std::isfinite(seconds))
            seconds = 0;

        const double ticks = m_Residual + seconds / TickSeconds;
        if (ticks >= static_cast<double>(std::numeric_limits<uint64_t>::max()))
        {
            m_Residual = 0;
            return {.count = CatchUpLimit, .dropped = std::numeric_limits<uint64_t>::max()};
        }
        const auto whole = static_cast<uint64_t>(ticks);
        m_Residual = ticks - static_cast<double>(whole);
        const auto count = static_cast<uint32_t>(std::min<uint64_t>(whole, CatchUpLimit));
        // Avoid interpolating backwards into the last paused tick on resume.
        if (count)
            m_ShowCurrent = false;
        return {count, m_ShowCurrent ? 1.0f : static_cast<float>(m_Residual), whole - count};
    }

    void FrameClock::Pause()
    {
        m_Paused = true;
        m_Residual = 0;
    }

    void FrameClock::Resume()
    {
        if (std::exchange(m_Paused, false))
        {
            m_Step = false;
            m_Rebase = true;
            m_ShowCurrent = true;
        }
    }

    void TickInput::Press(KeyCode key)
    {
        if (m_Held.insert(key).second)
            ++m_Presses[key];
    }

    void TickInput::Release(KeyCode key)
    {
        if (m_Held.erase(key))
            ++m_Releases[key];
    }

    void TickInput::EndTick()
    {
        m_Presses.clear();
        m_Releases.clear();
    }
}
