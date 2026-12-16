import unittest
from pathlib import Path


class WorkflowMatrixTests(unittest.TestCase):
    def test_single_platform_selection_keeps_all_required_check_jobs(self):
        workflow = (Path(__file__).resolve().parents[3] / ".github/workflows/build.yml").read_text()
        self.assertIn("os: [ubuntu-24.04, windows-2022, macos-15]", workflow)
        self.assertNotIn("fromJSON(inputs.platform", workflow)
        self.assertIn("|| 'macos-latest' }}", workflow)
        self.assertNotIn("runs-on: macos-latest", workflow)
        self.assertIn("macos-15", workflow)
        self.assertIn(
            "(inputs.platform == 'all' || matrix.os == inputs.platform)",
            workflow,
        )


if __name__ == "__main__":
    unittest.main()
