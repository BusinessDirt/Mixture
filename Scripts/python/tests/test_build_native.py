import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from BuildNative import build_command


class NativeBuildTests(unittest.TestCase):
    def test_windows_uses_solution_folder_for_tests_only(self):
        self.assertIn(r"/t:Test\Tests", build_command("Windows", "Tests"))
        self.assertIn("/t:Editor", build_command("Windows", "Editor"))

    def test_darwin_selects_one_scheme(self):
        for target in ("Tests", "Editor"):
            self.assertEqual(build_command("Darwin", target)[-3:], ["-scheme", target, "build"])

    def test_linux_uses_available_cache_and_builds_one_target(self):
        with patch("BuildNative.shutil.which", return_value="/usr/bin/ccache"):
            self.assertEqual(build_command("Linux", "Tests")[-3:],
                             ["CC=ccache gcc", "CXX=ccache g++", "Tests"])
        with patch("BuildNative.shutil.which", return_value=None):
            self.assertEqual(build_command("Linux", "Editor")[-2:], ["config=release", "Editor"])

    def test_rejects_unknown_targets_and_platforms(self):
        with self.assertRaises(ValueError):
            build_command("Windows", "Other")
        with self.assertRaises(ValueError):
            build_command("Other", "Editor")
