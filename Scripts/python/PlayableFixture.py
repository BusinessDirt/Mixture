"""Regenerate the deterministic, self-contained playable mesh fixture."""

import io
import json
import wave
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[2]
TRIANGLE = ROOT / "Tests/Fixtures/Playable/triangle.glb"


def chunk(kind: bytes, payload: bytes, padding: bytes) -> bytes:
    payload += padding * (-len(payload) % 4)
    return struct.pack("<I4s", len(payload), kind) + payload


def triangle_glb(*, subdivide: bool = False) -> bytes:
    positions = struct.pack("<9f", -1, -1, 0, 1, -1, 0, 0, 1, 0)
    normals = struct.pack("<9f", *((0, 0, 1) * 3))
    texcoords = struct.pack("<6f", 0, 0, 1, 0, 0.5, 1)
    indices = (0, 1, 2)
    if subdivide:
        positions += struct.pack("<3f", 0, -1, 0)
        normals += struct.pack("<3f", 0, 0, 1)
        texcoords += struct.pack("<2f", 0.5, 0)
        indices = (0, 3, 2, 3, 1, 2)
    vertices = len(positions) // 12
    index_bytes = struct.pack(f"<{len(indices)}H", *indices)
    data = positions + normals + texcoords + index_bytes
    document = {
        "asset": {"version": "2.0"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                    "indices": 3}]}],
        "buffers": [{"byteLength": len(data)}],
        "bufferViews": [{"buffer": 0, "byteOffset": start, "byteLength": size}
                        for start, size in [(0, len(positions)), (len(positions), len(normals)),
                                            (len(positions + normals), len(texcoords)),
                                            (len(data) - len(index_bytes), len(index_bytes))]],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": vertices, "type": "VEC3",
             "min": [-1, -1, 0], "max": [1, 1, 0]},
            {"bufferView": 1, "componentType": 5126, "count": vertices, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": vertices, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
        ],
    }
    body = chunk(b"JSON", json.dumps(document, separators=(",", ":")).encode(), b" ")
    body += chunk(b"BIN\0", data, b"\0")
    return struct.pack("<4sII", b"glTF", 2, 12 + len(body)) + body


def stage_assets(root: Path, *, include_mesh: bool = True) -> None:
    """Populate a fresh test root. Never replace an existing project."""
    root.mkdir(parents=True, exist_ok=False)

    def write(relative: str, payload: bytes, identity: int, kind: int) -> None:
        path = root / relative
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(payload)
        (root / (relative + ".meta")).write_text(f"GUID={identity}\nType={kind}\n", encoding="ascii")

    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as click:
        click.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
        click.writeframes(b"".join(struct.pack("<h", (240 - i) * (40 if i < 12 else -4))
                                   for i in range(240)))
    write("AudioClip/click.wav", buffer.getvalue(), 103, 6)
    write("Script/Player.cs", TRIANGLE.with_name("Player.cs").read_bytes(), 104, 7)
    if include_mesh:
        write("Mesh/triangle.glb", TRIANGLE.read_bytes(), 71, 2)
    write("Material/surface", b"Material 2 Shader 101 Texture albedo 102 Parameters 3 "
          b"metallic float 0.25 roughness float 0.375 tiling float2 1 1\n", 72, 4)
    write("Shader/Default.slang", (ROOT / "Assets/Shader/Default.slang").read_bytes(), 101, 3)
    write("Texture/white.tga", bytes([0, 0, 2] + [0] * 9 + [1, 0, 1, 0, 24, 0, 255, 255, 255]), 102, 1)


if __name__ == "__main__":
    TRIANGLE.parent.mkdir(parents=True, exist_ok=True)
    TRIANGLE.write_bytes(triangle_glb())
