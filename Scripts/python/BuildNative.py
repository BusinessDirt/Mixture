"""Build one generated Release target from the repository root."""

import argparse
import os
import platform
import shutil
import subprocess


def build_command(system: str, target: str) -> list[str]:
    if target not in ("Tests", "Editor"):
        raise ValueError(f"Unknown native target: {target}")
    if system == "Windows":
        # MSBuild solution targets include the Premake solution folder.
        project = r"Test\Tests" if target == "Tests" else target
        return ["msbuild", "Mixture.sln", "/m", "/p:Configuration=Release",
                "/p:Platform=x64", f"/t:{project}"]
    if system == "Darwin":
        return ["xcodebuild", "-workspace", "Mixture.xcworkspace",
                "-configuration", "Release", "-scheme", target, "build"]
    if system == "Linux":
        args = ["make", f"-j{os.cpu_count() or 1}", "config=release"]
        if shutil.which("ccache"):
            args.extend(["CC=ccache gcc", "CXX=ccache g++"])
        return [*args, target]
    raise ValueError(f"Unsupported platform: {system}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("Tests", "Editor"))
    args = parser.parse_args()
    raise SystemExit(subprocess.call(build_command(platform.system(), args.target)))
