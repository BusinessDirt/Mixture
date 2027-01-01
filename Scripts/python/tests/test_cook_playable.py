import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from CookPlayable import cook, HEADER, ENTRY, TRIANGLE


class CookTests(unittest.TestCase):
    def test_seekable_levels(self):
        data = cook(7)
        self.assertEqual(HEADER.unpack_from(data), (b"MXCH", 1, 4, 48))
        for i in range(4):
            identity, rev, kind, level, offset, size, decoded, codec, dep = ENTRY.unpack_from(data, 16 + i*48)
            self.assertEqual((rev, size, codec), (7, decoded, 0))
            self.assertEqual(dep, i-1 if i % 2 else 0xffffffff)
            payload = data[offset:offset+size]
            self.assertEqual(len(payload), size)
            if kind == 1:
                self.assertEqual((identity, size), (102, 4 if level else 16))
            else:
                self.assertEqual((identity, payload[:4]), (71, b"glTF"))
                self.assertEqual(payload == TRIANGLE.read_bytes(), bool(level))
        self.assertEqual(data, cook(7))
        self.assertEqual(TRIANGLE.with_suffix(".mxch").read_bytes(), cook())
        with self.assertRaises(ValueError):
            cook(0)
