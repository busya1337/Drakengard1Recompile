"""Synthetic regression coverage for PAL split stack adjustments."""

import csv
import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from pal_delay_slots import repair


class PalDelaySlotTests(unittest.TestCase):
    def test_repairs_taken_and_fallthrough_and_incremental_units(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "work").mkdir()
            source = root / "generated/lift-011"
            source.mkdir(parents=True)
            incremental = root / "build/native/guest_0"
            incremental.mkdir(parents=True)
            elf = bytearray(4096 + 0x1000)
            rows = []
            table = ""
            paths = []
            for index in range(11):
                pc = 0x120000 + index * 0x40
                slot = pc + 4
                target = slot + 8
                branch = (4 << 26) | 2
                struct.pack_into("<II", elf, 4096 + pc - 0x120000, branch, 0x27BDFFF0)
                rows.append({"Start": hex(pc), "End": hex(slot)})
                table += f"// 0x{target:x}\n// 0x{slot:x}\n"
                name = f"fn_{pc:08X}_0x{pc:x}.cpp"
                original = (
                    f"// 0x{pc:x}: 0x{branch:x} BEQ\n"
                    f"        if (branch_taken_0x{pc:x}) {{\n"
                    f"            ctx->pc = 0x{target:X}u;\n"
                    "        }\n"
                    f"    ctx->pc = 0x{slot + 4:X}u;\n}}"
                )
                for parent in (source, incremental):
                    path = parent / name
                    path.write_text(original)
                    paths.append(path)
            (root / "work/wide.elf").write_bytes(elf)
            with (root / "work/functions-rus.csv").open("w", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=["Start", "End"])
                writer.writeheader()
                writer.writerows(rows)
            (source / "register_functions.cpp").write_text(table)
            repair(root, incremental=True)
            results = [path.read_text() for path in paths]
            for index in range(11):
                pc = 0x120000 + index * 0x40
                for result in results[index * 2:index * 2 + 2]:
                    self.assertIn(f"// PAL split delay slot at 0x{pc + 4:x}", result)
                    adjustment = re.search(
                        rf"if \(branch_taken_0x{pc:x}\) \{{"
                        r"\s*// PAL split delay slot[^\n]*\n"
                        r"\s*SET_GPR_S32\(ctx, 29, \(int32_t\)ADD32\(GPR_U32\(ctx, 29\), "
                        r"(0x[0-9a-fA-F]+|[0-9]+)u\)\);",
                        result,
                    )
                    self.assertIsNotNone(adjustment)
                    self.assertEqual(int(adjustment.group(1), 0), 0xFFFFFFF0)
                    self.assertEqual(result.count("SET_GPR_S32"), 1)
                    self.assertIn(f"    ctx->pc = 0x{pc + 4:X}u;\n}}", result)
            repair(root, incremental=True)
            self.assertEqual(results, [path.read_text() for path in paths])
