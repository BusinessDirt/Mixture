"""Exercise the editor in two independent processes against a disposable project."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from PlayableFixture import TRIANGLE, stage_assets


def reopen(editor: Path, scenario: str) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        assets = root / "Assets"
        stage_assets(assets, include_mesh=False)
        shutil.copyfile(TRIANGLE, root / "triangle.glb")

        def run(mode: str) -> str:
            command = [editor.resolve(), "--smoke-test", "--playable-" + mode]
            env = os.environ.copy()
            if sys.platform == "darwin":
                env["MTL_DEBUG_LAYER"] = "1"
                command.extend(["-ApplePersistenceIgnoreState", "YES"])
            result = subprocess.run(command, cwd=root, env=env, timeout=30,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            output = result.stdout
            match = re.search(r"Playable mesh ([1-9]\d*) material 72\b", output)
            if (result.returncode or not match or "/ERROR]" in output
                    or "Editor smoke test passed" not in output or "Playable indexed material" not in output):
                print(output)
                raise RuntimeError(f"{mode} failed with exit code {result.returncode}")
            if mode == "play" and re.findall(r"Play session restored (\d+)", output) != ["1", "2", "3"]:
                print(output)
                raise RuntimeError("Three play sessions did not complete")
            return match[1]

        identity = run("save")
        scene = assets / "Scene/Main.mxscene"
        before = scene.read_bytes()
        for name in ("Mesh/triangle.glb", "Material/surface"):
            source = assets / name
            target = source.parent / "moved" / source.name
            target.parent.mkdir()
            source.rename(target)
            Path(str(source) + ".meta").rename(str(target) + ".meta")
        if run("play" if scenario == "play" else "open") != identity or scene.read_bytes() != before:
            raise RuntimeError("Scene or referenced mesh changed during reopen")
        print("Scene reopened with original mesh and material IDs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--scenario", choices=["reopen", "play"], default="reopen")
    args = parser.parse_args()
    reopen(args.editor, args.scenario)
