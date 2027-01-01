import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import PlayableFixture as fixture


class PlayableFixtureTests(unittest.TestCase):
    def test_staged_assets_have_stable_ids_and_reproduce_triangle(self):
        self.assertEqual(fixture.TRIANGLE.read_bytes(), fixture.triangle_glb())
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / "Assets"
            fixture.stage_assets(root)
            for file, identity, kind in [("Mesh/triangle.glb", 71, 2), ("Material/surface", 72, 4),
                                         ("Shader/Default.slang", 101, 3), ("Texture/white.tga", 102, 1),
                                         ("AudioClip/click.wav", 103, 6), ("Script/Player.cs", 104, 7)]:
                self.assertTrue((root / file).is_file())
                self.assertEqual((root / (file + ".meta")).read_text(), f"GUID={identity}\nType={kind}\n")
            with self.assertRaises(FileExistsError):
                fixture.stage_assets(root)
