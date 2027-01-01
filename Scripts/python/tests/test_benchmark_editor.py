import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from BenchmarkEditor import parse_timestamp, peak_ram_mb, summarize


class BenchmarkTimestampTests(unittest.TestCase):
    def test_peak_memory_preserves_zero_and_ignores_missing_samples(self):
        self.assertIsNone(peak_ram_mb([-1, -1]))
        self.assertEqual(peak_ram_mb([-1, 0]), 0)
        self.assertEqual(peak_ram_mb([48, -1, 56]), 56)

    def test_runtime_samples_keep_missing_events_separate(self):
        output = "MIX_BENCHMARK_V3 12\nMIX_FIRST_DRAW 10\nMIX_API Metal\n"
        output += "MIX_FRAME 1 2 3 1 2 4 -1 0 5 6 7 8 9 10\n" * 600
        row = "MIX_RUNTIME 1 2 3 4 5 -1 0 0 0 0\n"
        with self.assertRaises(RuntimeError):
            summarize(output + row)
        metrics = summarize(output + row * 599 + row.replace("-1", "7"))["runtime_ms"]
        self.assertEqual(metrics["event_to_present"]["count"], 1)
        self.assertEqual(metrics["event_to_present"]["median"], 7)
        self.assertEqual(metrics["acquire"]["p99"], 2)
        self.assertEqual(summarize(output + row * 600)["runtime_ms"]["event_to_present"], {"count": 0})

    def test_workload_distributions(self):
        header = "MIX_BENCHMARK_V3 12\nMIX_FIRST_DRAW 10\nMIX_API Metal\n"
        for scene, draws, passes in (("small", 1, 1), ("single-pass", 4096, 1), ("many-pass", 4096, 64)):
            rows = "".join(f"MIX_FRAME 1 2 3 {draws} {passes} 4 -1 0 {i} 6 7 8 9 10\n" for i in range(600))
            result = summarize(header + rows, scene)
            self.assertEqual(result["scene"], scene)
            self.assertIsNone(result["gpu_ms"])
            self.assertEqual(result["recording_ms"], {"median": 299.5, "p95": 569})
            self.assertEqual(result["submission_ms"]["median"], 6)
            self.assertEqual(result["frame_wait_ms"]["median"], 10)
        self.assertIsNone(result["native_state_calls"])
        state = "MIX_STATE_CALLS 6\n"
        self.assertEqual(summarize(header + rows + state * 600, scene)["native_state_calls"]["p95"], 6)
        with self.assertRaisesRegex(RuntimeError, "Incomplete native state-call"):
            summarize(header + rows + state * 599, scene)
        worker = "MIX_WORKER_PASSES 64\n"
        parallel = summarize(header + rows + worker * 600, "many-pass", parallel=True)
        self.assertEqual(parallel["worker_passes"], 64)
        with self.assertRaisesRegex(RuntimeError, "Unexpected parallel pass counts"):
            summarize(header + rows + worker * 599 + "MIX_WORKER_PASSES 0\n", "many-pass", parallel=True)
        with self.assertRaisesRegex(RuntimeError, "Unexpected draws"):
            summarize(header + rows, "single-pass")

    def test_reads_requested_timestamp(self):
        output = "MIX_BENCHMARK_V2 123.5\nMIX_FIRST_DRAW 18.25\n"
        self.assertEqual(parse_timestamp(output, "MIX_FIRST_DRAW"), 18.25)

    def test_missing_timestamp_has_actionable_error(self):
        with self.assertRaisesRegex(RuntimeError, "missing timing marker MIX_FIRST_DRAW"):
            parse_timestamp("MIX_BENCHMARK_V2 123.5\n", "MIX_FIRST_DRAW")

    def test_malformed_timestamp_has_actionable_error(self):
        with self.assertRaisesRegex(RuntimeError, "invalid timing marker MIX_FIRST_DRAW"):
            parse_timestamp("MIX_FIRST_DRAW unavailable\n", "MIX_FIRST_DRAW")


if __name__ == "__main__":
    unittest.main()
