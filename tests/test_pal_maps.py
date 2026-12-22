"""Synthetic PAL map tests. No game files needed."""

import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from translate_pal import split
from prepare_firmware import SIF_RANGES


class PalMapTests(unittest.TestCase):
    def test_return_includes_delay_slot(self):
        code = struct.pack("<4I", 0, 0x03E00008, 0, 0)
        self.assertEqual(split(code, 0, 16, 0, []), [(0, 12), (12, 16)])

    def test_local_calls_and_prologues(self):
        code = struct.pack("<5I", 0x0C000003, 0, 0, 0, 0x27BDFFF0)
        self.assertEqual(split(code, 0, 20, 0, []), [(0, 12), (12, 16), (16, 20)])

    def test_preserve_high_segment_and_skip_nonlocal_calls(self):
        code = struct.pack("<4I", 0x0C000002, 0, 0x0C001020, 0)
        base = 0x80000000
        self.assertEqual(
            split(code, base, base + 16, 0, []),
            [(base, base + 8), (base + 8, base + 16)],
        )

    def test_sif_ranges_are_disjoint_and_word_aligned(self):
        previous = 0
        for start, end in SIF_RANGES:
            self.assertLessEqual(previous, start)
            self.assertLess(start, end)
            self.assertEqual((start | end) & 3, 0)
            previous = end
        self.assertEqual(sum(b - a for a, b in SIF_RANGES), 2432)
