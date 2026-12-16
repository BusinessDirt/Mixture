import unittest
from pathlib import Path


class SceneHierarchyCompatibilityTests(unittest.TestCase):
    def test_scene_constructor_and_context_switch_are_public(self):
        header = (Path(__file__).resolve().parents[3]
                  / "Editor/include/Panels/SceneHierarchyPanel.hpp").read_text()
        self.assertIn("SceneHierarchyPanel(Ref<Scene> scene = nullptr)", header)
        self.assertIn("void SetContext(const Ref<Scene>& scene)", header)


if __name__ == "__main__":
    unittest.main()
