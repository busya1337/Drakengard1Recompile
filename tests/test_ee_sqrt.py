import math
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIFT_DIR = ROOT / "generated" / "lift-011"
sys.path.insert(0, str(ROOT / "scripts"))

from ee_sqrt import correct_sqrt_sources


_BODY = re.compile(r"ctx->f\[(\d+)\] = FPU_SQRT_S\(ctx->f\[(\d+)\]\);")


def instruction(pc, ft, fd, *, fs=0):
    word = 0x46000004 | (ft << 16) | (fs << 11) | (fd << 6)
    return (
        f"// 0x{pc:x}: 0x{word:08x} c1 0x{word & 0x001fffff:x}\n"
        f"ctx->pc = 0x{pc:x}u;\n"
        f"ctx->f[{fd}] = FPU_SQRT_S(ctx->f[{fs}]);\n"
    )


class EeSqrtTests(unittest.TestCase):
    def test_corrects_ft_and_preserves_known_correct_source(self):
        wrong = instruction(0x1000, 12, 3)
        correct = instruction(0x1004, 12, 12).replace(
            "FPU_SQRT_S(ctx->f[0])", "FPU_SQRT_S(ctx->f[12])"
        )
        self.assertEqual(
            correct_sqrt_sources(wrong + correct),
            wrong.replace("FPU_SQRT_S(ctx->f[0])", "FPU_SQRT_S(ctx->f[12])")
            + correct,
        )
        self.assertEqual(correct_sqrt_sources(correct), correct)

    def test_sqrt_values_and_destination_source_aliases(self):
        three_four_five = instruction(0x2000, 4, 5)
        triple_norm = instruction(0x2004, 12, 12)
        text = correct_sqrt_sources(three_four_five + triple_norm)
        bodies = [tuple(map(int, match)) for match in _BODY.findall(text)]

        registers = {
            4: float(sum(x * x for x in (3, 4))),
            12: float(sum(x * x for x in (3, 4, 12))),
        }
        results = [math.sqrt(registers[src]) for _dst, src in bodies]
        self.assertEqual(results, [5.0, 13.0])
        self.assertEqual(bodies, [(5, 4), (12, 12)])

        # Destination may alias the unused fs field; ft remains the input.
        alias = instruction(0x2008, 12, 0)
        fixed_alias = correct_sqrt_sources(alias)
        self.assertIn("ctx->f[0] = FPU_SQRT_S(ctx->f[12]);", fixed_alias)

    def test_ft_zero_and_unrelated_text_are_unchanged(self):
        normal = instruction(0x3000, 0, 7)
        unrelated = "// no SQRT.S instruction here\nctx->f[2] = 3.0f;\n"
        self.assertEqual(correct_sqrt_sources(normal), normal)
        self.assertEqual(correct_sqrt_sources(unrelated), unrelated)

    def test_rejects_guard_opcode_destination_and_body_drift(self):
        source = instruction(0x4000, 12, 3)
        malformed = (
            source.replace("ctx->pc = 0x4000u", "ctx->pc = 0x4004u"),
            source.replace("0x460c00c4", "0x460c00c0"),
            source.replace("ctx->f[3] =", "ctx->f[4] ="),
            source.replace("ctx->f[0]);", "ctx->f[1]);"),
            source.replace("c1 0x", "c0 0x"),
            source.replace("FPU_SQRT_S(ctx->f[0])", "FPU_SQRT_S(ctx->f[0]) + 1"),
        )
        for text in malformed:
            with self.subTest(text=text):
                with self.assertRaises(ValueError):
                    correct_sqrt_sources(text)

    @unittest.skipUnless(LIFT_DIR.is_dir(), "private generated lift is not present")
    def test_read_only_lift_inventory(self):
        sites = changed = files_with_sites = 0
        for path in LIFT_DIR.glob("*.cpp"):
            original = path.read_text(encoding="utf-8")
            corrected = correct_sqrt_sources(original)
            file_sites = original.count("FPU_SQRT_S")
            sites += file_sites
            files_with_sites += file_sites > 0
            if corrected != original:
                old_lines = original.splitlines()
                new_lines = corrected.splitlines()
                changed += sum(
                    1 for before, after in zip(old_lines, new_lines)
                    if before != after and "FPU_SQRT_S" in before
                )
            self.assertEqual(correct_sqrt_sources(corrected), corrected)

        self.assertEqual((sites, files_with_sites, changed), (186, 136, 99))


if __name__ == "__main__":
    unittest.main()
