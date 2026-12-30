"""Synthetic PAL map tests. No game files needed."""

import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import translate_pal
from translate_pal import probe_addresses, probe_function_ids, split
from prepare_firmware import SIF_RANGES


class PalMapTests(unittest.TestCase):
    def test_probe_function_id_alternatives_and_plain_ids(self):
        self.assertEqual(
            probe_function_ids(
                "fn_0018C34(0|4)_ fn_00(130818|130828|13F6A4)_ fn_00146B08_"
            ),
            {0x18C340, 0x18C344, 0x130818, 0x130828, 0x13F6A4, 0x146B08},
        )

    def test_probe_function_ids_from_actor_factory_probe(self):
        probe = (
            Path(__file__).resolve().parents[1]
            / "native/runner/cmake/actor_factory_probe.cmake"
        )
        self.assertEqual(
            probe_function_ids(probe.read_text()),
            {
                0x18C340, 0x18C344,
                0x130818, 0x130828, 0x13F6A4,
                0x1693EC, 0x1694B8,
                0x146B08,
                0x16764C, 0x1677E0, 0x167AC4, 0x167C54, 0x167E54,
                0x185B88, 0x185338,
                0x283C6C,
                0x1710A4, 0x194680, 0x18C6FC, 0x194BCC,
                0x184EC0, 0x18653C, 0x179A40, 0x179A44,
                0x17C5F4, 0x1776F4, 0x194D78, 0x18C804,
            },
        )

    def test_probe_function_ids_skip_nonmatching_and_malformed_text(self):
        self.assertEqual(
            probe_function_ids(
                "not_fn_00123456_ fn_GARBAGE_ fn_00(123|)_ "
                "fn_00(12|34_ fn_0012|34_"
            ),
            set(),
        )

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

    def test_probe_function_addresses_support_plain_and_grouped_forms(self):
        text = """
        if(name MATCHES "^fn_00(1274C8|1776F4|179758|19F068)_")
        elseif(name MATCHES "^fn_0018C34(0|4)_")
        elseif(name STREQUAL "fn_00146B08_0x146b08.cpp")
        elseif(name MATCHES "^fn_(0019DD4C|0019DD50)_")
        """
        self.assertEqual(probe_addresses(text), {
            0x1274C8, 0x1776F4, 0x179758, 0x19F068,
            0x18C340, 0x18C344, 0x146B08, 0x19DD4C, 0x19DD50,
        })

    def test_probe_function_addresses_reject_malformed_forms(self):
        for text in (
            "fn_0018C34(0|4_",
            "fn_(0018C340|)_",
            "fn_0018C34(0|44)_",
            "fn_0018C34()_",
            "fn_0018G340_",
            "fn_0018C340|0018C344_",
            "fn_0018C34((0|4))_",
            "fn_0018C34(0|4)(5|6)_",
            "fn__",
        ):
            with self.subTest(text=text):
                with self.assertRaises(ValueError):
                    probe_addresses(text)

    def test_probe_cmake_files_parse(self):
        root = Path(__file__).resolve().parents[1] / "native/runner/cmake"
        addresses = set()
        for path in root.glob("*probe.cmake"):
            addresses.update(probe_addresses(path.read_text(encoding="utf-8")))
        self.assertTrue({0x18C340, 0x18C344, 0x1274C8, 0x146B08, 0x19DD4C} <= addresses)

    def test_conf_writes_relative_recompiler_paths_and_config_argument(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "Рабочий стол/kit"
            (root / "work/kernel-image-002").mkdir(parents=True)
            old = Path.cwd()
            os.chdir(root)
            try:
                with patch.object(translate_pal, "ROOT", root), \
                        patch.object(translate_pal, "inspect_elf", return_value={"load_segments": []}), \
                        patch.object(translate_pal, "validate_map", return_value=1), \
                        patch.object(translate_pal.subprocess, "run") as run, \
                        contextlib.redirect_stdout(io.StringIO()):
                    translate_pal.conf(
                        Path("work/kernel-image-002/kernel.elf"),
                        Path("work/kernel-image-002/functions-005.csv"),
                        "kernel-005",
                        [(0, 4)],
                    )
            finally:
                os.chdir(old)
            cfg = root / "work/kernel-image-002/functions-005.toml"
            text = cfg.read_text(encoding="utf-8")
            self.assertIn('input = "work/kernel-image-002/kernel.elf"', text)
            self.assertIn('ghidra_output = "work/kernel-image-002/functions-005.csv"', text)
            self.assertIn('output = "generated/kernel-005"', text)
            self.assertNotIn(str(root), text)
            self.assertNotIn("Рабочий", text)
            command = run.call_args.args[0]
            self.assertEqual(command[-1], "work/kernel-image-002/functions-005.toml")
            self.assertFalse(Path(command[-1]).is_absolute())

    def test_sif_ranges_are_disjoint_and_word_aligned(self):
        previous = 0
        for start, end in SIF_RANGES:
            self.assertLessEqual(previous, start)
            self.assertLess(start, end)
            self.assertEqual((start | end) & 3, 0)
            previous = end
        self.assertEqual(sum(b - a for a, b in SIF_RANGES), 2432)
