import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import SmokeEditor


class FakeEditor:
    def __init__(self, args, cwd, env, stdout, stderr):
        self.returncode = 0
        stdout.write(
            b"Reactive Reloading asset\nReloaded Shader Asset 1\n"
            b"Reloaded Shader Asset 1\nEditor smoke test passed\n"
        )

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def poll(self):
        return 0

    def wait(self, timeout=None):
        return 0


class SmokeLaunchTests(unittest.TestCase):
    def test_normal_smoke_reaches_editor_launch_without_capture(self):
        with patch.object(SmokeEditor.subprocess, "Popen",
                          Mock(side_effect=FakeEditor)) as launch:
            result = SmokeEditor.smoke(Path("Editor"))

        self.assertEqual(result, 0)
        launch.assert_called_once()


if __name__ == "__main__":
    unittest.main()
