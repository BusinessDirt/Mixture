"""Measure Release editor sessions in isolated asset directories."""

import argparse
import json
import math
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


def measure(editor: Path, disable_reuse: bool = False, grid=None, force_bind=False, workload=None, parallel=False, vulkan=False) -> dict:
    with editor.open("rb") as binary, mmap.mmap(binary.fileno(), 0, access=mmap.ACCESS_READ) as data:
        if data.find(b"MIX_BENCHMARK_V3") < 0:
            raise RuntimeError("Rebuild the Release Editor target before running the benchmark")
    with tempfile.TemporaryDirectory() as root:
        shutil.copytree(Path(__file__).resolve().parents[2] / "Assets", Path(root) / "Assets")
        env = os.environ.copy()
        env.pop("MIXTURE_DISABLE_PLAN_REUSE", None)
        if disable_reuse:
            env["MIXTURE_DISABLE_PLAN_REUSE"] = "1"
        args = [editor.resolve(), "--benchmark"]
        if platform.system() == "Darwin":
            args.extend(["-ApplePersistenceIgnoreState", "YES"])
        if vulkan:
            args.append("--vulkan")
        if parallel:
            args.append("--parallel-recording")
        if workload:
            args.append("--no-ui")
            if workload != "small":
                args.append(f"--{workload}")
        if grid:
            args.append(f"--{grid}-grid")
        env.pop("MIXTURE_FORCE_MATERIAL_BIND", None)
        if force_bind:
            env["MIXTURE_FORCE_MATERIAL_BIND"] = "1"
        run = subprocess.run(args, cwd=root, text=True, env=env,
                             stdout=subprocess.PIPE, timeout=90, check=True)
    result = summarize(run.stdout, workload, grid, parallel)
    if vulkan and result["backend"] != "Vulkan":
        raise RuntimeError("Vulkan requested but unavailable. Rebuild the Release Editor.")
    return result


def summarize(output: str, workload=None, grid=None, parallel=False) -> dict:
    """Validate the observed workload before publishing any distributions."""
    rows = [list(map(float, line.split()[1:])) for line in output.splitlines()
            if line.startswith("MIX_FRAME ")]
    if len(rows) != 600 or any(len(row) != 14 for row in rows):
        raise RuntimeError("Incomplete benchmark output")
    (frames, graph, ram, draws, passes, cpu, gpu, allocations,
     recording, submission, descriptors, staging, barriers, waits) = zip(*rows)
    backend = next((line.removeprefix("MIX_API ") for line in output.splitlines()
                    if line.startswith("MIX_API ")), None)
    if backend not in ("Metal", "Vulkan"):
        raise RuntimeError("Missing or unknown graphics API")
    if workload:
        expected = {"small": (1, 1), "single-pass": (4096, 1), "many-pass": (4096, 64)}
        if set(zip(draws, passes)) != {expected[workload]}:
            raise RuntimeError(f"Unexpected draws or passes for {workload}: {set(zip(draws, passes))}")
    workers = [int(line.split()[1]) for line in output.splitlines() if line.startswith("MIX_WORKER_PASSES ")]
    calls = [int(line.split()[1]) for line in output.splitlines() if line.startswith("MIX_STATE_CALLS ")]
    if calls and (len(calls) != len(rows) or min(calls) < 1):
        raise RuntimeError("Incomplete native state-call counters")
    if parallel or workers:
        expected_workers = 64 if parallel and workload == "many-pass" else 0
        if len(workers) != len(rows) or set(workers) != {expected_workers}:
            raise RuntimeError(f"Unexpected parallel pass counts for {workload}: {set(workers)}")
    if grid and min(draws) < 257:
        raise RuntimeError("Missing material grid")
    if min(draws) < 1 or (not workload and min(passes) < 2) or max(graph) == 0:
        raise RuntimeError("Expected an active scene and UI with statistics enabled")

    def summary(samples):
        return {"median": statistics.median(samples), "p95": sorted(samples)[569]}

    runtime = [list(map(float, line.split()[1:])) for line in output.splitlines()
               if line.startswith("MIX_RUNTIME ")]
    timing = {}
    if runtime:
        if len(runtime) != len(rows) or any(len(row) != 10 for row in runtime):
            raise RuntimeError("Incomplete runtime counters")
        for index, key in enumerate(("slot_wait", "acquire", "queue_delay", "join", "publication", "event_to_present")):
            values = [row[index] for row in runtime if index != 5 or row[index] != -1]
            if any(x < 0 or not math.isfinite(x) for x in values):
                raise RuntimeError(f"Invalid runtime samples for {key}")
            timing[key] = {"count": len(values)}
            if values:
                ordered = sorted(values)
                timing[key].update(median=statistics.median(values),
                                   p95=ordered[math.ceil(.95 * len(values)) - 1],
                                   p99=ordered[math.ceil(.99 * len(values)) - 1])

    return {"runtime_ms": timing, "backend": backend, "scene": workload or grid or "default",
            "native_state_calls": summary(calls) if calls else None,
            "worker_passes": workers[0] if workers else None,
            "recording_ms": summary(recording), "submission_ms": summary(submission),
            "descriptor_allocations": summary(descriptors), "staging_bytes": summary(staging),
            "barrier_calls": summary(barriers), "frame_wait_ms": summary(waits),
            "startup_ms": parse_timestamp(output, "MIX_BENCHMARK_V3"), "first_draw_ms": parse_timestamp(output, "MIX_FIRST_DRAW"),
            "frame_ms": summary(frames), "compile_ms": summary(graph), "render_cpu_ms": summary(cpu),
            "gpu_ms": summary(gpu) if min(gpu) > 0 else None,
            "transient_allocations": sum(allocations),
            "peak_ram_mb": peak_ram_mb(ram), "median_draws": statistics.median(draws)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--compare-plans", action="store_true")
    modes.add_argument("--compare-materials", action="store_true")
    modes.add_argument("--rhi", action="store_true", help="Compare three UI-free RHI workloads")
    parser.add_argument("--parallel-recording", action="store_true", help="Opt into parallel RHI graphics recording")
    parser.add_argument("--vulkan", action="store_true", help="Run the RHI benchmark on Vulkan")
    args = parser.parse_args()
    if args.vulkan and not args.rhi:
        parser.error("--vulkan requires --rhi")
    if args.parallel_recording and not args.rhi:
        parser.error("--parallel-recording requires --rhi")
    if args.rhi:
        workloads = ("small", "single-pass", "many-pass")
        results = {"host": platform.platform(), "warmup": 120, "samples": 600,
                   "runs": {scene: [] for scene in workloads}}
        for _ in range(3):
            for scene in workloads:
                results["runs"][scene].append(measure(
                    args.editor, workload=scene, parallel=args.parallel_recording, vulkan=args.vulkan))
        print(json.dumps(results, indent=2))
        raise SystemExit(0)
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
