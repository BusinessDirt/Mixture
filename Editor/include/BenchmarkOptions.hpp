#pragma once

namespace Mixture
{
	constexpr bool ShouldRunBenchmark(bool benchmarkRequested, bool materialGridRequested)
	{
		return benchmarkRequested || materialGridRequested;
	}
} // namespace Mixture
