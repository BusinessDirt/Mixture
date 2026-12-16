"""Run a bounded editor session against disposable copies of the project assets."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def validate_output(output: str, returncode: int, recovery: bool = False,
                   stress: bool = False, no_ui: bool = False, capture_exists: bool = False) -> bool:
    passed = (returncode == 0 and "Editor smoke test passed" in output
              and "Reactive Reloading asset" in output
              and output.count("Reloaded Shader Asset") >= 2
              and (recovery or "/ERROR]" not in output))
    if recovery:
        initial, failed, after = output.partition("Shader Compilation Failed")
        fallback, restored, final = after.partition("generation 2")
        unexpected = [line for line in output.splitlines() if "/ERROR]" in line
                      and "Shader compile error" not in line and "Shader Compilation Failed" not in line]
        passed = (passed and not unexpected and "generation 1" in initial
                  and "Smoke scene draw" in initial and bool(failed) and bool(restored)
                  and "Smoke scene draw" in fallback and "Smoke scene draw" in final
                  and "Editor smoke test passed" in final and "/ERROR]" not in final)
    if stress:
        passed = (passed and "Smoke texture green" in output and "Smoke texture red" in output
                  and "Smoke resize complete" in output
                  and (no_ui or "Smoke viewport reopened" in output))
    if capture_exists:
        passed = passed and "Metal frame captured" in output and capture_exists
    return passed


def smoke(executable: Path, no_ui: bool = False, recovery: bool = False, stress: bool = False, capture=None) -> int:
    assets = Path(__file__).resolve().parents[2] / "Assets"
    env = os.environ.copy()
    if sys.platform == "darwin":
        env["MTL_DEBUG_LAYER"] = "1"
    if capture is not None:
        if sys.platform != "darwin" or capture.exists() or capture.suffix != ".gputrace":
            raise ValueError("Metal capture requires a new .gputrace path on macOS")
        env.update(MTL_CAPTURE_ENABLED="1", MIXTURE_METAL_CAPTURE=str(capture.resolve()))
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        shutil.copytree(assets, root / "Assets", ignore=shutil.ignore_patterns("*.meta"))
        shader = root / "Assets/Shader/Default.slang"
        texture = root / "Assets/Texture/Smoke.tga"
        args = [executable.resolve(), "--smoke-test"]
        if no_ui:
            args.append("--no-ui")
        if stress:
            args.append("--stress-resources")
            texture.parent.mkdir(exist_ok=True)
            # Uncompressed 1x1 BGR TGA with a green pixel.
            header = bytes([0, 0, 2] + [0] * 9 + [1, 0, 1, 0, 24, 0])
            texture.write_bytes(header + bytes([0, 255, 0]))
        log = root / "editor.log"
        with log.open("wb") as stream:
            with subprocess.Popen(args, cwd=root, env=env,
                                  stdout=stream, stderr=subprocess.STDOUT) as editor:
                deadline = time.monotonic() + 30
                try:
                    while editor.poll() is None and time.monotonic() < deadline:
                        if shader.with_suffix(".slang.meta").exists():
                            # Allow the initial decode and watcher scan to finish.
                            time.sleep(1)
                            if stress:
                                texture.write_bytes(header + bytes([0, 0, 255]))
                            if recovery:
                                original = shader.read_bytes()
                                shader.write_bytes(b"invalid shader !!!")
                                time.sleep(1.25)
                                shader.write_bytes(original)
                            with shader.open("a", encoding="utf-8") as file:
                                file.write("\n// smoke test reload\n")
                            break
                        time.sleep(0.05)
                    editor.wait(timeout=max(0, deadline - time.monotonic()))
                except subprocess.TimeoutExpired:
                    editor.kill()
                    editor.wait()
                    print("Editor timed out", file=sys.stderr)
                finally:
                    if editor.poll() is None:
                        editor.kill()
        output = log.read_text(errors="replace")
        print(output)
        passed = validate_output(output, editor.returncode, recovery, stress, no_ui,
                                 bool(capture and capture.exists()))
        return 0 if passed else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--no-ui", action="store_true")
    parser.add_argument("--recovery", action="store_true")
    parser.add_argument("--stress", action="store_true")
    parser.add_argument("--capture", type=Path)
    args = parser.parse_args()
    raise SystemExit(smoke(args.executable, args.no_ui, args.recovery, args.stress, args.capture))
