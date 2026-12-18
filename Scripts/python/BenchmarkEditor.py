"""Measure three Release editor sessions using the default scene and isolated assets."""

import argparse
import json
import mmap
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import tempfile


def peak_ram_mb(samples):
    """The editor emits -1 for an unavailable sample. Zero is a valid reading."""
    return max((value for value in samples if value >= 0), default=None)


def parse_timestamp(output: str, marker: str) -> float:
    line = next((line for line in output.splitlines() if line.startswith(marker + " ")), None)
    if line is None:
        raise RuntimeError(f"Benchmark output is missing timing marker {marker}")
    try:
        return float(line.split()[1])
    except (IndexError, ValueError) as error:
        raise RuntimeError(f"Benchmark output has an invalid timing marker {marker}") from error


def measure(editor: Path, disable_reuse: bool = False, grid=None, force_bind=False) -> dict:
    with editor.open("rb") as binary, mmap.mmap(binary.fileno(), 0, access=mmap.ACCESS_READ) as data:
        if data.find(b"MIX_BENCHMARK_V2") < 0:
            raise RuntimeError("Rebuild the Release Editor target before running the benchmark")
    with tempfile.TemporaryDirectory() as root:
        shutil.copytree(Path(__file__).resolve().parents[2] / "Assets", Path(root) / "Assets")
        env = os.environ.copy()
        env.pop("MIXTURE_DISABLE_PLAN_REUSE", None)
        if disable_reuse:
            env["MIXTURE_DISABLE_PLAN_REUSE"] = "1"
        args = [editor.resolve(), "--benchmark"]
        if grid:
            args.append(f"--{grid}-grid")
        env.pop("MIXTURE_FORCE_MATERIAL_BIND", None)
        if force_bind:
            env["MIXTURE_FORCE_MATERIAL_BIND"] = "1"
        run = subprocess.run(args, cwd=root, text=True, env=env,
                             stdout=subprocess.PIPE, timeout=90, check=True)
    rows = [list(map(float, line.split()[1:])) for line in run.stdout.splitlines()
            if line.startswith("MIX_FRAME ")]
    if len(rows) != 600 or any(len(row) != 8 for row in rows):
        raise RuntimeError("Incomplete benchmark output")
    frames, graph, ram, draws, passes, cpu, gpu, allocations = zip(*rows)
    if grid and min(draws) < 257:
        raise RuntimeError("Missing material grid")
    if min(draws) < 1 or min(passes) < 2 or max(graph) == 0:
        raise RuntimeError("Expected an active scene and UI with statistics enabled")

    def summary(samples):
        return {"median": statistics.median(samples), "p95": sorted(samples)[569]}

    return {"startup_ms": parse_timestamp(run.stdout, "MIX_BENCHMARK_V2"), "first_draw_ms": parse_timestamp(run.stdout, "MIX_FIRST_DRAW"),
            "frame_ms": summary(frames), "compile_ms": summary(graph), "render_cpu_ms": summary(cpu),
            "gpu_ms": summary(gpu) if min(gpu) > 0 else None,
            "transient_allocations": sum(allocations),
            "peak_ram_mb": peak_ram_mb(ram), "median_draws": statistics.median(draws)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("--compare-plans", action="store_true")
    parser.add_argument("--compare-materials", action="store_true")
    args = parser.parse_args()
    if args.compare_materials:
        results = {"host": platform.platform()}
        for grid in ("shared", "distinct"):
            modes = {"forced": [], "adjacent": []}
            for force in (True, False, False, True, True, False):
                modes["forced" if force else "adjacent"].append(measure(args.editor, grid=grid, force_bind=force))
            results[grid] = modes
        print(json.dumps(results, indent=2))
        raise SystemExit(0)
    if args.compare_plans:
        results = {"host": platform.platform(), "compiled": [], "reused": []}
        for disabled in (True, False, False, True, True, False):
            results["compiled" if disabled else "reused"].append(measure(args.editor, disabled))
        print(json.dumps(results, indent=2))
        raise SystemExit(0)
    print(json.dumps({"host": platform.platform(), "runs": [measure(args.editor) for _ in range(3)]}, indent=2))
