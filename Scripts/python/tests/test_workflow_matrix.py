import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from BuildMatrix import build_matrix


class WorkflowMatrixTests(unittest.TestCase):
    runners = {
        "ubuntu-24.04": "ubuntu-latest",
        "windows-2022": "windows-latest",
        "macos-15": "macos-latest",
    }

    def test_platform_selection_preserves_all_required_checks(self):
        for platform in (None, "", "all", *self.runners):
            with self.subTest(platform=platform):
                jobs = build_matrix(platform)["include"]
                self.assertEqual(len(jobs), 3)
                self.assertEqual({j["os"]: j["check"] for j in jobs}, self.runners)
                expected = {platform} if platform in self.runners else set(self.runners)
                self.assertEqual({j["os"] for j in jobs if j["selected"]}, expected)

    def test_unknown_platform_cannot_silently_skip_all_builds(self):
        with self.assertRaises(ValueError):
            build_matrix("macos-latest")

    def test_workflow_uses_plan_for_native_steps(self):
        workflow = (Path(__file__).resolve().parents[3] / ".github/workflows/build.yml").read_text()
        quick, native = workflow.split("\n  build:\n")
        self.assertIn("BuildMatrix.py", quick)
        self.assertIn("fromJSON(needs.quick.outputs.matrix)", native)
        self.assertIn("Build on ${{ matrix.check }}", native)
        self.assertIn("runs-on: ${{ matrix.os }}", native)
        self.assertNotIn("inputs.platform", native)
        steps = re.split(r"(?m)^\s*- name: ", native)[1:]
        names = {step.splitlines()[0] for step in steps}
        self.assertTrue({"Build Tests", "Run Tests", "Upload Test Results", "Build Editor"} <= names)
        for step in steps:
            name = step.splitlines()[0]
            with self.subTest(step=name):
                condition = re.search(r"(?m)^\s*if: (.+)$", step)
                self.assertIsNotNone(condition)
                guard = condition.group(1)
                if name == "Report excluded platform":
                    self.assertIn("!matrix.selected", guard)
                else:
                    self.assertRegex(guard, r"^(?:always\(\) && )?matrix\.selected(?: && |$)")
                if name == "Build Editor":
                    self.assertIn("inputs.scope == 'full'", guard)


if __name__ == "__main__":
    unittest.main()
