"""Cook independently seekable raw RGBA mips and GLB mesh levels for the shared triangle."""

import argparse
from pathlib import Path
import struct

from PlayableFixture import TRIANGLE, triangle_glb

HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<QQIIQIIII")
NONE = 0xffffffff


def cook(revision: int = 1) -> bytes:
    if not 0 < revision < 2**64:
        raise ValueError("revision must be a nonzero uint64")
    if TRIANGLE.read_bytes() != triangle_glb():
        raise ValueError("Regenerate the canonical triangle before cooking")
    white = bytes([255] * 4)
    # Kind 1 is a mip, 2 is an LOD. Coarse chunks precede refinements.
    chunks = [(102, 1, 1, white, NONE), (102, 1, 0, white * 4, 0),
              (71, 2, 1, TRIANGLE.read_bytes(), NONE), (71, 2, 0, triangle_glb(subdivide=True), 2)]
    offset = HEADER.size + len(chunks) * ENTRY.size
    table = bytearray(HEADER.pack(b"MXCH", 1, len(chunks), ENTRY.size))
    data = bytearray()
    for identity, kind, level, payload, dependency in chunks:
        table.extend(ENTRY.pack(identity, revision, kind, level, offset + len(data),
                                len(payload), len(payload), 0, dependency))
        data.extend(payload)
    return bytes(table + data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    parser.add_argument("--revision", type=int, default=1)
    args = parser.parse_args()
    payload = cook(args.revision)
    with args.destination.open("xb") as output:
        output.write(payload)
