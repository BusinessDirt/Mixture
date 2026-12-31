"""Regenerate the deterministic, self-contained playable mesh fixture."""

import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[2]
TRIANGLE = ROOT / "Tests/Fixtures/Playable/triangle.glb"


def chunk(kind: bytes, payload: bytes, padding: bytes) -> bytes:
    payload += padding * (-len(payload) % 4)
    return struct.pack("<I4s", len(payload), kind) + payload


def triangle_glb() -> bytes:
    positions = struct.pack("<9f", -1, -1, 0, 1, -1, 0, 0, 1, 0)
    normals = struct.pack("<9f", *((0, 0, 1) * 3))
    texcoords = struct.pack("<6f", 0, 0, 1, 0, 0.5, 1)
    data = positions + normals + texcoords + struct.pack("<3H", 0, 1, 2)
    document = {
        "asset": {"version": "2.0"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                    "indices": 3}]}],
        "buffers": [{"byteLength": len(data)}],
        "bufferViews": [{"buffer": 0, "byteOffset": start, "byteLength": size}
                        for start, size in [(0, 36), (36, 36), (72, 24), (96, 6)]],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
             "min": [-1, -1, 0], "max": [1, 1, 0]},
            {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"},
        ],
    }
    body = chunk(b"JSON", json.dumps(document, separators=(",", ":")).encode(), b" ")
    body += chunk(b"BIN\0", data, b"\0")
    return struct.pack("<4sII", b"glTF", 2, 12 + len(body)) + body


if __name__ == "__main__":
    TRIANGLE.parent.mkdir(parents=True, exist_ok=True)
    TRIANGLE.write_bytes(triangle_glb())
