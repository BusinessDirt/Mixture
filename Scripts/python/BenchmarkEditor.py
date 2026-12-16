"""Measure three Release editor sessions using the default scene and isolated assets."""

import argparse
import json
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import tempfile


def measure(editor: Path) -> dict:
    with tempfile.TemporaryDirectory() as root:
        shutil.copytree(Path(__file__).resolve().parents[2] / "Assets", Path(root) / "Assets")
        run = subprocess.run([editor.resolve(), "--benchmark"], cwd=root, text=True,
                             stdout=subprocess.PIPE, timeout=90, check=True)
    rows = [list(map(float, line.split()[1:])) for line in run.stdout.splitlines()
            if line.startswith("MIX_FRAME ")]
    if len(rows) != 600 or any(len(row) != 5 for row in rows):
        raise RuntimeError("Incomplete benchmark output")
    frames, graph, ram, draws, passes = zip(*rows)
    if min(draws) < 1 or min(passes) < 2 or max(graph) == 0:
        raise RuntimeError("Expected an active scene and UI with statistics enabled")

    def summary(samples):
        return {"median": statistics.median(samples), "p95": sorted(samples)[569]}

    return {"frame_ms": summary(frames), "compile_ms": summary(graph),
            "peak_ram_mb": max(ram), "median_draws": statistics.median(draws)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    args = parser.parse_args()
    print(json.dumps({"host": platform.platform(), "runs": [measure(args.editor) for _ in range(3)]}, indent=2))
