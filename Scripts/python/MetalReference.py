"""Capture the offscreen Metal fixture and retain timing samples for each trial."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import platform
import statistics
import struct
import subprocess
import xml.etree.ElementTree as ET
import zlib


def png_chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def capture(test: Path, folder: Path):
    folder.mkdir(parents=True, exist_ok=False)
    subprocess.run([test.resolve(), "--gtest_filter=MetalReferenceTests.PlayableUVAndDepth",
                    f"--gtest_output=xml:{folder.resolve() / 'capture.xml'}"],
                   env=dict(os.environ, MIXTURE_REFERENCE_DIR=str(folder.resolve())), check=True)
    raw = (folder / "reference.rgba").read_bytes()
    if len(raw) != 1280*720*4:
        raise ValueError("Incomplete pixel readback")
    image = b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", struct.pack(">IIBBBBB", 1280, 720, 8, 6, 0, 0, 0))
    rows = b"".join(b"\x00" + raw[i:i+5120] for i in range(0, len(raw), 5120))
    (folder / "reference.png").write_bytes(image + png_chunk(b"IDAT", zlib.compress(rows)) + png_chunk(b"IEND", b""))
    with (folder / "timings.csv").open() as file:
        samples = list(csv.DictReader(file))
    trials = []
    for trial in range(3):
        frames = [row for row in samples if int(row["trial"]) == trial]
        if [int(row["frame"]) for row in frames] != list(range(120, 720)):
            raise ValueError("Incomplete frame sample")
        timing = {"peak_device_allocated_bytes": max(int(row["allocated_bytes"]) for row in frames)}
        for metric in ("wall_ms", "gpu_ms"):
            values = sorted(float(row[metric]) for row in frames)
            timing[metric] = ({"p50": statistics.median(values), "p95": values[569], "p99": values[593]}
                              if all(math.isfinite(v) and v > 0 for v in values) else None)
        trials.append(timing)

    def read(*cmd):
        return subprocess.check_output(cmd, text=True).strip()

    metadata = {"commit": read("git", "rev-parse", "HEAD"), "os": platform.platform(),
                "driver_os_build": read("sw_vers", "-buildVersion"), "sdk": read("xcrun", "--show-sdk-version"),
                "gpu": ET.parse(folder / "capture.xml").find(".//property[@name='Adapter']").attrib["value"],
                "backend": "Metal", "configuration": "Release", "samples": 1, "resolution": [1280, 720],
                "color": "RGBA8 UNORM linear UV visualization", "depth": "D32 float, triangle 0.25, receiver 0.75",
                "camera": "fixed clip-space projection", "warmup_per_trial": 120, "frames_per_trial": 600,
                "timing": "offscreen submit and wait idle per frame, no presentation", "trials": trials}
    (folder / "manifest.json").write_text(json.dumps(metadata, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("tests", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    capture(args.tests, args.output)
