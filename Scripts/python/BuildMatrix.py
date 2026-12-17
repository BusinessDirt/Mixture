"""Generate the native job matrix for build.yml."""

import json
import os

# Keep the stable master ruleset names independent of runner upgrades.
RUNNERS = {
    "ubuntu-24.04": "ubuntu-latest",
    "windows-2022": "windows-latest",
    "macos-15": "macos-latest",
}


def build_matrix(platform=None):
    platform = platform or "all"  # pull_request has no dispatch inputs
    if platform != "all" and platform not in RUNNERS:
        raise ValueError(f"Unknown build platform: {platform}")

    return {"include": [
        {"os": runner, "check": check, "selected": platform in ("all", runner)}
        for runner, check in RUNNERS.items()
    ]}


if __name__ == "__main__":
    print("matrix=" + json.dumps(build_matrix(os.getenv("PLATFORM"))))
