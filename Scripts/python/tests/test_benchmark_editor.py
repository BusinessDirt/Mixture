import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from BenchmarkEditor import parse_timestamp, peak_ram_mb


class BenchmarkTimestampTests(unittest.TestCase):
    def test_peak_memory_preserves_zero_and_ignores_missing_samples(self):
        self.assertIsNone(peak_ram_mb([-1, -1]))
        self.assertEqual(peak_ram_mb([-1, 0]), 0)
        self.assertEqual(peak_ram_mb([48, -1, 56]), 56)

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
