#pragma once

#include "Mixture/Input/KeyCodes.hpp"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace Mixture
{
    struct TickBatch
    {
        uint32_t count = 0;
        float alpha = 0;
        uint64_t dropped = 0;
    };

    /** Owner-thread simulation clock. Advance takes elapsed monotonic seconds. */
    class FrameClock
    {
    public:
        static constexpr double TickSeconds = 1.0 / 60;
        static constexpr uint32_t CatchUpLimit = 4;

        /** Discard invalid intervals and report whole ticks beyond the catch-up limit. */
        TickBatch Advance(double seconds);
        /** Pause shows the latest state and discards accumulated wall time. */
        void Pause();
        /** Request one update on the next paused frame. */
        void Step() { m_Step = m_Paused; }
        /** Ignore the first interval spanning the resume boundary. */
        void Resume();

    private:
        double m_Residual = 0;
        bool m_Paused = false;
        bool m_Step = false;
        bool m_Rebase = false;
        bool m_ShowCurrent = false;
    };

    /** Owner-thread keyboard state. Multiple transitions survive frames without simulation. */
    class TickInput
    {
    public:
        void Press(KeyCode key);
        void Release(KeyCode key);
        bool Held(KeyCode key) const { return m_Held.contains(key); }
        uint64_t Presses(KeyCode key) const { return m_Presses.contains(key) ? m_Presses.at(key) : 0; }
        uint64_t Releases(KeyCode key) const { return m_Releases.contains(key) ? m_Releases.at(key) : 0; }
        /** Clear edges once all fixed layers have read this tick. */
        void EndTick();

    private:
        std::unordered_set<KeyCode> m_Held;
        std::unordered_map<KeyCode, uint64_t> m_Presses, m_Releases;
    };
}
