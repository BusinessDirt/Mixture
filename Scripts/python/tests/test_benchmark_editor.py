import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from BenchmarkEditor import parse_timestamp


class BenchmarkTimestampTests(unittest.TestCase):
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
