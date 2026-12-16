import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from SmokeEditor import validate_output


class SmokeEditorRecoveryTests(unittest.TestCase):
    def recovery_log(self, reactive=True):
        lines = [
            "Reloaded Shader Asset: 7 generation 1",
            "Smoke scene draw",
            "[/ERROR] Shader compile error: invalid shader",
            "[/ERROR] Shader Compilation Failed",
            "Smoke scene draw",
            "Reactive Reloading asset: Default.slang",
            "Reloaded Shader Asset: 7 generation 2",
            "Smoke scene draw",
            "Editor smoke test passed",
        ]
        if not reactive:
            lines.remove("Reactive Reloading asset: Default.slang")
        return "\n".join(lines)

    def test_recovery_requires_reactive_reload_baseline(self):
        self.assertTrue(validate_output(self.recovery_log(), 0, recovery=True))
        self.assertFalse(validate_output(self.recovery_log(reactive=False), 0, recovery=True))

    def test_recovery_allows_expected_shader_error_lines(self):
        self.assertTrue(validate_output(self.recovery_log(), 0, recovery=True))
        self.assertFalse(validate_output(self.recovery_log(), 0, recovery=False))


if __name__ == "__main__":
    unittest.main()
