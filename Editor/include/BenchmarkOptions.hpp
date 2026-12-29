#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Mixture
{
    /** A fresh window starts with the first completed scene draw in each editor process. */
    class BenchmarkWindow
    {
    public:
        static constexpr size_t Samples = 600;

        std::optional<size_t> Next()
        {
            if (Complete())
                return std::nullopt;
            const auto frame = m_Frame++;
            if (frame < Warmup)
                return std::nullopt;
            return frame - Warmup;
        }

        bool Complete() const { return m_Frame == Warmup + Samples; }

    private:
        static constexpr size_t Warmup = 120;
        size_t m_Frame = 0;
    };

    struct BenchmarkWorkload
    {
        uint32_t Passes;
        uint32_t Draws;
        bool Parallel = false;

        static constexpr BenchmarkWorkload Small() { return {1, 1}; }
        static constexpr BenchmarkWorkload Single() { return {1, 4096}; }
        static constexpr BenchmarkWorkload Many() { return {64, 64}; }
    };

	constexpr bool ShouldRunBenchmark(bool benchmarkRequested, bool materialGridRequested)
	{
		return benchmarkRequested || materialGridRequested;
	}

    /** Diagnose unsupported benchmark requests before constructing a graphics context. */
    constexpr const char* BenchmarkError(std::string_view option, bool statisticsEnabled)
    {
        if (!statisticsEnabled && ShouldRunBenchmark(option == "--benchmark",
                option == "--shared-grid" || option == "--distinct-grid"))
            return "Benchmarks require render statistics. Run the Release Editor.";
        return nullptr;
    }
} // namespace Mixture
