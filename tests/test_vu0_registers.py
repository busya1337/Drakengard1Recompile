"""Synthetic emitter-contract checks; no game files or installed tools needed."""
import contextlib
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import prepare_vu0_registers as vu

FUNCTION = "void fn_synthetic(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\n"


def synthetic_grid():
    blocks = []
    for pc, opcode, fs, ft, broadcast, blend in vu.GRID_SUBS:
        left, right = f"ctx->vu0_vf[{fs}]", f"ctx->vu0_vf[{ft}]"
        if broadcast:
            right = f"_mm_shuffle_ps({right}, {right}, _MM_SHUFFLE(0,0,0,0))"
        blocks.append(f"    // 0x{pc:x}: 0x{opcode:x}  synthetic SUB shape\n"
                      f"    ctx->pc = 0x{pc:x}u;\n"
                      f"    {{ __m128 res = PS2_VSUB({left}, {right}); "
                      "__m128i mask = _mm_set_epi32(-1, -1, -1, -1); "
                      f"ctx->vu0_vf[0] = {blend}(ctx->vu0_vf[0], res, _mm_castsi128_ps(mask)); }}\n")
    return FUNCTION + "".join(blocks) + "}\n"


def synthetic_minmax(bindings, fd):
    blocks = []
    for pc, opcode, operation, ft in bindings:
        left, right = f"ctx->vu0_vf[{fd}]", f"ctx->vu0_vf[{ft}]"
        blocks.append(f"    // 0x{pc:x}: 0x{opcode:x}  synthetic\n"
                      f"    ctx->pc = 0x{pc:x}u;\n"
                      f"    {{ __m128 res = _mm_{operation}_ps({left}, {right}); "
                      "__m128i mask = _mm_set_epi32(0, -1, -1, -1); "
                      f"{left} = _mm_blendv_ps({left}, res, _mm_castsi128_ps(mask)); }}\n")
    return FUNCTION + "".join(blocks) + "}\n"


def synthetic_activation():
    return synthetic_minmax(((0x130848, 0x4bc2212f, "min", 2),
                             (0x13084c, 0x4bc3212b, "max", 3)), 4)


def synthetic_clamp():
    return synthetic_minmax(((0x1b827c, 0x4bcd632f, "min", 13),
                             (0x1b8280, 0x4bce632b, "max", 14)), 12)


def synthetic_actor_clamp(first_pc):
    return synthetic_minmax(((first_pc, 0x4bc2086f, "min", 2),
                             (first_pc + 4, 0x4bc3086b, "max", 3)), 1)


def synthetic_result_flags():
    blocks = []
    for pc, opcode in ((0x1000, 0x4ba95b2c), (0x1004, 0x4baa4b6c)):
        blocks.append(f"    // 0x{pc:x}: 0x{opcode:x}  vsub.xyzw synthetic\n"
                      f"    ctx->pc = 0x{pc:x}u;\n"
                      "    { __m128 res = PS2_VSUB(ctx->vu0_vf[1], ctx->vu0_vf[2]); "
                      "ctx->vu0_vf[0] = _mm_blendv_ps(ctx->vu0_vf[0], res, "
                      "_mm_castsi128_ps(_mm_set1_epi32(-1))); }\n")
    for pc in (0x1014, 0x1018):
        blocks.append(f"    // 0x{pc:x}: 0x48428800  cfc2.ni $v0, $vi17 synthetic\n"
                      f"    ctx->pc = 0x{pc:x}u;\n"
                      "    const uint32_t value = ctx->vu0_mac_flags;\n")
    return FUNCTION + "".join(blocks) + "}\n"


def synthetic_competing_results(newer="vsub.xyzw"):
    blocks = []
    for pc, opcode, mnemonic in (
            (0x3000, 0x4be3053c, "vaddq.x"),
            (0x3004, 0x4be3053c, newer)):
        if mnemonic == "vnop":
            blocks.append(f"    // 0x{pc:x}: 0x4a0002ff  vnop\n")
            continue
        blocks.append(f"    // 0x{pc:x}: 0x{opcode:x}  {mnemonic} synthetic\n"
                      "    { __m128 res = PS2_VADD(ctx->vu0_vf[1], ctx->vu0_vf[2]); "
                      "consume(res); }\n")
    blocks.append("    // 0x3018: 0x48428800  cfc2.ni $v0, $vi17 synthetic\n"
                  "    ctx->pc = 0x3018u;\n")
    return FUNCTION + "".join(blocks) + "}\n"


def synthetic_vcallmsr():
    return (FUNCTION
            + "    // 0x2fc60c: 0x48c4d800  ctc2.ni     $a0, $vi27\n"
            + "    ctx->pc = 0x2fc60cu;\n"
            + "    ctx->vu0_cmsar0 = GPR_U32(ctx, 4);\n"
            + "    // 0x2fc610: 0x3e00008  jr          $ra\n"
            + "    ctx->pc = 0x2FC610u;\n"
            + "    {\n"
            + "        const uint32_t jumpTarget = GPR_U32(ctx, 31);\n"
            + "        ctx->pc = 0x2FC614u;\n"
            + "        ctx->in_delay_slot = true;\n"
            + "        ctx->branch_pc = 0x2FC610u;\n"
            + "        // 0x2fc614: 0x4a00d839  vcallmsr    $vi27 (Delay Slot)\n"
            + "        {     uint16_t instr_index = ctx->vi[27] & 0x1FF;     "
              "uint32_t target_byte_addr = (uint32_t)instr_index << 3;     "
              "ctx->vu0_pc = target_byte_addr;     "
              "runtime->vu0StartMicroProgram(rdram, ctx, target_byte_addr); }\n"
            + "        ctx->in_delay_slot = false;\n"
            + "        ctx->pc = jumpTarget;\n"
            + "    }\n}\n")


def instruction(pc, word, mnemonic, body, *, operands=" synthetic", indent="    ",
                pc_line=True):
    text = f"{indent}// 0x{pc:x}: 0x{word:x}  {mnemonic}{operands}\n"
    if pc_line:
        text += f"{indent}ctx->pc = 0x{pc:x}u;\n"
    return text + f"{indent}{body}\n"


def fpu_s(funct, fs, ft, fd=0):
    return (0x11 << 26) | (0x10 << 21) | (ft << 16) | (fs << 11) | (fd << 6) | funct


def synthetic_fpu_addsub():
    return "".join((
        instruction(0x5000, fpu_s(0x00, 12, 2, 12), "add.s",
                    "ctx->f[12] = FPU_ADD_S(ctx->f[12], ctx->f[2]);"),
        instruction(0x5004, fpu_s(0x01, 12, 1, 12), "sub.s",
                    "ctx->f[12] = FPU_SUB_S(ctx->f[12], ctx->f[1]);"),
        instruction(0x5008, fpu_s(0x18, 3, 1), "adda.s",
                    "FPU_SET_ACC(ctx, FPU_ADD_S(ctx->f[3], ctx->f[1]));"),
        instruction(0x500c, fpu_s(0x1E, 4, 1), "madda.s",
                    "FPU_SET_ACC(ctx, FPU_ADD_S(ctx->f_acc, FPU_MUL_S("
                    "ctx->f[4], ctx->f[1])));"),
        instruction(0x5010, fpu_s(0x1C, 3, 0, 6), "madd.s",
                    "ctx->f[6] = FPU_ADD_S(ctx->f_acc, FPU_MUL_S("
                    "ctx->f[3], ctx->f[0]));"),
    ))


def synthetic_vu_macro_ops():
    return "".join((
        instruction(0x5100, 0x4a063bbc, "vdiv",
                    "{ float fs = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[7], "
                    "ctx->vu0_vf[7], _MM_SHUFFLE(0,0,0,0))); float ft = "
                    "_mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[6], ctx->vu0_vf[6], "
                    "_MM_SHUFFLE(0,0,0,0))); ctx->vu0_q = (ft != 0.0f) ? "
                    "(fs / ft) : 0.0f; }"),
        instruction(0x5104, 0x4a6403be, "vrsqrt",
                    "{ float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[4], "
                    "ctx->vu0_vf[4], _MM_SHUFFLE(0,0,0,0))); ctx->vu0_q = "
                    "(ft > 0.0f) ? (1.0f / sqrtf(ft)) : 0.0f; }"),
        "    // 0x5108: 0x4a2403bd  .word       0x4A2403BD                   "
        "# vsqrt       $Q, $vf4x # 00200000 <InstrIdType: R5900_COP2_SPECIAL2>\n"
        "    ctx->pc = 0x5108u;\n"
        "    { float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[4], "
        "ctx->vu0_vf[4], _MM_SHUFFLE(0,0,0,0))); ctx->vu0_q = "
        "sqrtf(std::max(0.0f, ft)); }\n",
        instruction(0x510c, 0x4a6d617c, "vftoi0.zw",
                    "{ __m128 src = ctx->vu0_vf[12]; src = _mm_mul_ps(src, "
                    "_mm_set1_ps(1.0f)); __m128i res_i = _mm_cvttps_epi32(src); "
                    "__m128 res = _mm_castsi128_ps(res_i); __m128i mask = "
                    "_mm_set_epi32(-1, -1, 0, 0); ctx->vu0_vf[13] = "
                    "_mm_blendv_ps(ctx->vu0_vf[13], res, "
                    "_mm_castsi128_ps(mask)); }"),
        instruction(0x5110, 0x4be9497d, "vftoi4.xyzw",
                    "{ __m128 src = ctx->vu0_vf[9]; src = _mm_mul_ps(src, "
                    "_mm_set1_ps(16.0f)); __m128i res_i = _mm_cvttps_epi32(src); "
                    "__m128 res = _mm_castsi128_ps(res_i); __m128i mask = "
                    "_mm_set_epi32(-1, -1, -1, -1); ctx->vu0_vf[9] = "
                    "_mm_blendv_ps(ctx->vu0_vf[9], res, "
                    "_mm_castsi128_ps(mask)); }"),
        instruction(0x5114, 0x4be4217e, "vftoi12.xyzw",
                    "{ __m128 src = ctx->vu0_vf[4]; src = _mm_mul_ps(src, "
                    "_mm_set1_ps(4096.0f)); __m128i res_i = _mm_cvttps_epi32(src); "
                    "__m128 res = _mm_castsi128_ps(res_i); __m128i mask = "
                    "_mm_set_epi32(-1, -1, -1, -1); ctx->vu0_vf[4] = "
                    "_mm_blendv_ps(ctx->vu0_vf[4], res, "
                    "_mm_castsi128_ps(mask)); }"),
        instruction(0x5118, 0x4b0841fd, "vabs.x",
                    "{ __m128 res = _mm_and_ps(ctx->vu0_vf[8], "
                    "_mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); __m128i mask = "
                    "_mm_set_epi32(0, 0, 0, -1); ctx->vu0_vf[8] = "
                    "_mm_blendv_ps(ctx->vu0_vf[8], res, "
                    "_mm_castsi128_ps(mask)); }"),
        "    // 0x511c: 0x4b01043c  vrnext.x    $vf1, $R\n"
        "    ctx->pc = 0x511cu;\n" + vrnext_block(),
        instruction(0x5120, 0x48c2a000, "ctc2.ni",
                    "ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32("
                    "static_cast<int32_t>(GPR_U32(ctx, 2))));"),
        "    // 0x5124: 0x4bca51ff  .word       0x4BCA51FF                   "
        "# vclipw.xyz  $vf10, $vf10w # 00000000 <InstrIdType: R5900_COP2_SPECIAL2>\n"
        "    ctx->pc = 0x5124u;\n"
        "    { __m128 fs = ctx->vu0_vf[10]; __m128 ft = _mm_shuffle_ps("
        "ctx->vu0_vf[10], ctx->vu0_vf[10], _MM_SHUFFLE(3,3,3,3)); __m128 neg_ft = "
        "_mm_xor_ps(ft, _mm_castsi128_ps(_mm_set1_epi32(0x80000000))); __m128 gt = "
        "_mm_cmpgt_ps(fs, ft); __m128 lt = _mm_cmplt_ps(fs, neg_ft); uint32_t "
        "gt_mask = (uint32_t)_mm_movemask_ps(gt); uint32_t lt_mask = "
        "(uint32_t)_mm_movemask_ps(lt); uint32_t flags = ((lt_mask & 0x1) << 0) | "
        "((gt_mask & 0x1) << 1) | ((lt_mask & 0x2) << 1) | ((gt_mask & 0x2) << 2) | "
        "((lt_mask & 0x4) << 2) | ((gt_mask & 0x4) << 3); ctx->vu0_clip_flags = "
        "((ctx->vu0_clip_flags << 6) | (flags & 0x3F)) & 0xFFFFFF; }\n",
    ))


def vrnext_block():
    return (
        "    {\n"
        "    uint32_t r_vals[4];\n"
        "    _mm_storeu_si128((__m128i*)r_vals, _mm_castps_si128(ctx->vu0_r));\n"
        "\n"
        "    // Simple LFSR-based random number generation (PS2-like behavior)\n"
        "    uint32_t feedback = r_vals[0] ^ (r_vals[0] << 13) ^ "
        "(r_vals[1] >> 19) ^ (r_vals[2] << 7);\n"
        "    r_vals[0] = r_vals[1];\n"
        "    r_vals[1] = r_vals[2];\n"
        "    r_vals[2] = r_vals[3];\n"
        "    r_vals[3] = feedback;\n"
        "\n"
        "    ctx->vu0_r = _mm_castsi128_ps(_mm_loadu_si128((__m128i*)r_vals));\n"
        "}\n"
    )


def synthetic_vu_qword_and_scalar():
    vsqi_word = ((0x4be10b7d & ~((31 << 16) | (31 << 11))) |
                 (10 << 16) | (11 << 11))
    return "".join((
        instruction(0x5200, 0x4be10b7c, "vlqi.xyzw",
                    "{ uint32_t addr = ((uint32_t)(ctx->vi[1] & 0x3FF)) << 4; "
                    "__m128 res = _mm_castsi128_ps(READ128(addr)); __m128i mask = "
                    "_mm_set_epi32(-1, -1, -1, -1); ctx->vu0_vf[1] = "
                    "_mm_blendv_ps(ctx->vu0_vf[1], res, "
                    "_mm_castsi128_ps(mask)); ctx->vi[1] = (ctx->vi[1] + 1) & 0x3FF; }"),
        instruction(0x5204, vsqi_word, "vsqi.xyzw",
                    "{ uint32_t addr = ((uint32_t)(ctx->vi[11] & 0x3FF)) << 4; "
                    "__m128i old_val = READ128(addr); __m128 res = _mm_blendv_ps("
                    "_mm_castsi128_ps(old_val), ctx->vu0_vf[10], "
                    "_mm_castsi128_ps(_mm_set_epi32(-1, -1, -1, -1))); "
                    "WRITE128(addr, _mm_castps_si128(res)); ctx->vi[11] = "
                    "(ctx->vi[11] + 1) & 0x3FF; }"),
        instruction(0x5208, (0x00 << 26) | (3 << 21) | (2 << 16) | (9 << 11) | 0x0a,
                    "movz", "if (GPR_U64(ctx, 2) == 0) SET_GPR_VEC(ctx, 9, "
                    "GPR_VEC(ctx, 3));"),
        instruction(0x520c, (0x00 << 26) | (2 << 21) | (8 << 16) | (3 << 11) | 0x0b,
                    "movn", "if (GPR_U64(ctx, 8) != 0) SET_GPR_VEC(ctx, 3, "
                    "GPR_VEC(ctx, 2));"),
        instruction(0x5210, (0x08 << 26) | (7 << 21) | (7 << 16) | 0xFFFF,
                    "addi", "{ uint32_t tmp; bool ov; ADD32_OV(GPR_U32(ctx, 7), "
                    "(int32_t)4294967295, tmp, ov); if (ov) runtime->"
                    "SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); else "
                    "SET_GPR_S32(ctx, 7, (int32_t)tmp); }"),
        instruction(0x5214, (0x19 << 26) | (2 << 21) | (2 << 16) | 0xFFC0,
                    "daddiu", "SET_GPR_S64(ctx, 2, (int64_t)GPR_S64(ctx, 2) + "
                    "(int64_t)(int32_t)4294967232);"),
        instruction(0x5218, (13 << 21) | (2 << 16) | (13 << 11) | 0x2C,
                    "dadd", "{ int64_t a = (int64_t)GPR_S64(ctx, 13); int64_t b = "
                    "(int64_t)GPR_S64(ctx, 2); int64_t r = a + b; if (((a ^ b) >= 0) "
                    "&& ((a ^ r) < 0)) runtime->SignalException(ctx, "
                    "EXCEPTION_INTEGER_OVERFLOW); else SET_GPR_S64(ctx, 13, r); }"),
        instruction(0x521c, (0x1E << 26) | (5 << 21) | (2 << 16) | 0x30,
                    "lq", "SET_GPR_VEC(ctx, 2, READ128(ADD32(GPR_U32(ctx, 5), 48)));"),
        instruction(0x5220, (0x1F << 26) | (4 << 21) | (2 << 16),
                    "sq", "WRITE128(ADD32(GPR_U32(ctx, 4), 0), GPR_VEC(ctx, 2));"),
        instruction(0x5224, (0x36 << 26) | (5 << 21) | (4 << 16),
                    "lqc2", "ctx->vu0_vf[4] = _mm_castsi128_ps(READ128("
                    "ADD32(GPR_U32(ctx, 5), 0)));"),
        instruction(0x5228, (0x3E << 26) | (4 << 21) | (4 << 16),
                    "sqc2", "WRITE128(ADD32(GPR_U32(ctx, 4), 0), "
                    "_mm_castps_si128(ctx->vu0_vf[4]));"),
    ))


class Vu0RegistersTests(unittest.TestCase):
    def test_discard_write_keeps_rhs_and_vf0_reads(self):
        source = FUNCTION + "    ctx->vu0_vf[0] = READ128(side_effect());\n    consume(ctx->vu0_vf[0]);\n}\n"
        result = vu.prepare_source(source, "synthetic.cpp")
        self.assertIn("drakengard::discardVu0Write(READ128(side_effect()));", result)
        self.assertIn("consume(ctx->vu0_vf[0]);", result)
        self.assertEqual(result.count("drakengard::discardVu0Write("), 1)

    def test_unrelated_source_exactly_unchanged(self):
        source = FUNCTION + "    ctx->vu0_vf[1] = ctx->vu0_vf[0];\n}\n"
        self.assertEqual(vu.prepare_source(source, "synthetic.cpp"), source)

    def test_two_bound_helpers_keep_instruction_comments(self):
        result = vu.prepare_source(synthetic_grid(), vu.GRID_UNIT)
        self.assertEqual(result.count("drakengard::eeVu0Sub("), 2)
        self.assertIn("ctx, 0u, 15u, ctx->vu0_vf[13], ctx->vu0_vf[12]", result)
        self.assertIn("_MM_SHUFFLE(0,0,0,0)", result)
        self.assertNotIn("drakengard::discardVu0Write", result)
        for pc, opcode, *_ in vu.GRID_SUBS:
            self.assertIn(f"// 0x{pc:x}: 0x{opcode:x}", result)

    def test_anchor_and_signature_drift_rejected(self):
        source = synthetic_grid()
        for broken in (source.replace("PS2_VSUB", "_mm_sub_ps", 1),
                       source.replace("0x4be06004", "0x4be06005"),
                       source + source):
            with self.assertRaises(ValueError):
                vu.prepare_source(broken, vu.GRID_UNIT)
        with self.assertRaises(ValueError):
            vu.prepare_source("ctx->vu0_vf[0] = f();", "bad.cpp")
        with self.assertRaises(ValueError):
            vu.prepare_source(FUNCTION + "ctx->vu0_vf[0] += f();\n}", "bad.cpp")
        for assignment in ("ctx->vu0_vf[0] =\n f();", "ctx->vu0_vf[0] = other = f();"):
            with self.assertRaises(ValueError):
                vu.prepare_source(FUNCTION + assignment + "\n}", "bad.cpp")

    def test_prepared_units_are_not_accepted_as_originals(self):
        with self.assertRaises(ValueError):
            vu.prepare_source(vu.prepare_source(synthetic_grid(), vu.GRID_UNIT), vu.GRID_UNIT)

    def test_activation_bindings_and_drift(self):
        source = synthetic_activation()
        result = vu.prepare_source(source, vu.ACTIVATION_UNIT)
        self.assertEqual(result.count("drakengard::eeVu0MinMaxXyz("), 2)
        for broken in (source.replace("0x4bc2212f", "0x4bc2212e"),
                       source.replace("_mm_set_epi32(0, -1", "_mm_set_epi32(-1, -1", 1),
                       source.replace("ctx->vu0_vf[3]", "ctx->vu0_vf[5]"),
                       source + source):
            with self.assertRaises(ValueError):
                vu.prepare_source(broken, vu.ACTIVATION_UNIT)

    def test_clamp_bindings_and_drift(self):
        source = synthetic_clamp()
        result = vu.prepare_source(source, vu.CLAMP_UNIT)
        self.assertIn("eeVu0MinMaxXyz(ctx->vu0_vf[12], ctx->vu0_vf[13], false)", result)
        self.assertIn("eeVu0MinMaxXyz(ctx->vu0_vf[12], ctx->vu0_vf[14], true)", result)
        self.assertEqual(vu.prepare_source(source, "unrelated.cpp"), source)
        for broken in (source.replace("0x4bcd632f", "0x4bcd632e"),
                       source.replace("0x4bce632b", "0x4bce632a"),
                       source.replace("_mm_set_epi32(0, -1", "_mm_set_epi32(-1, -1", 1),
                       source.replace("ctx->vu0_vf[12]", "ctx->vu0_vf[11]", 1),
                       source.replace("ctx->vu0_vf[13]", "ctx->vu0_vf[14]", 1),
                       source.replace("_mm_max_ps", "_mm_min_ps", 1),
                       source + source):
            with self.assertRaises(ValueError):
                vu.prepare_source(broken, vu.CLAMP_UNIT)
        with self.assertRaises(ValueError):
            vu.prepare_source(result, vu.CLAMP_UNIT)

    def test_actor_clamp_bindings_and_drift(self):
        for name, first_pc in vu.ACTOR_CLAMPS.items():
            with self.subTest(name=name):
                source = synthetic_actor_clamp(first_pc)
                result = vu.prepare_source(source, name)
                self.assertIn("eeVu0MinMaxXyz(ctx->vu0_vf[1], ctx->vu0_vf[2], false)", result)
                self.assertIn("eeVu0MinMaxXyz(ctx->vu0_vf[1], ctx->vu0_vf[3], true)", result)
                self.assertEqual(result.count("drakengard::eeVu0MinMaxXyz("), 2)
                self.assertEqual(vu.prepare_source(source, "unrelated.cpp"), source)
                for broken in (source.replace(f"0x{first_pc:x}", f"0x{first_pc + 8:x}", 1),
                               source.replace("0x4bc2086f", "0x4bc2086e"),
                               source.replace("0x4bc3086b", "0x4bc3086a"),
                               source.replace("_mm_set_epi32(0, -1", "_mm_set_epi32(-1, -1", 1),
                               source.replace("ctx->vu0_vf[1]", "ctx->vu0_vf[4]", 1),
                               source.replace("ctx->vu0_vf[2]", "ctx->vu0_vf[3]", 1),
                               source.replace("_mm_min_ps", "_mm_max_ps", 1),
                               source + source):
                    with self.assertRaises(ValueError):
                        vu.prepare_source(broken, name)
                with self.assertRaises(ValueError):
                    vu.prepare_source(result, name)

    def test_result_flags_snapshot_order_and_vf0_discard(self):
        source = synthetic_result_flags()
        bindings = vu.audit_source_batch((("synthetic.cpp", source),), strict=False)
        result = vu.prepare_source(source, "synthetic.cpp", bindings["synthetic.cpp"])
        self.assertEqual(result.count("drakengard::eeVu0ResultFlags("), 2)
        self.assertIn("vu0_mac_snapshots[0] = drakengard::eeVu0ResultFlags(ctx, "
                      "0xdu, res);", result)
        self.assertIn("vu0_mac_snapshot_valid[1] = true;", result)
        self.assertLess(result.index("ctx->vu0_mac_flags = vu0_mac_snapshots[0]"),
                        result.index("ctx->vu0_mac_flags = vu0_mac_snapshots[1]"))
        self.assertEqual(result.count("drakengard::discardVu0Write("), 2)
        self.assertLess(result.index("eeVu0ResultFlags(ctx, 0xdu, res)"),
                        result.index("drakengard::discardVu0Write("))

    def test_newer_fmac_wins_and_vnop_falls_back(self):
        source = synthetic_competing_results()
        bindings = vu.audit_source_batch((("synthetic.cpp", source),), strict=False)
        self.assertEqual(set(bindings["synthetic.cpp"]["producers"]), {0x3004})

        fallback = synthetic_competing_results(newer="vnop").replace(
            "0x3000: 0x4be3053c  vaddq.x",
            "0x3000: 0x4be3053c  vmaddw.xyzw")
        bindings = vu.audit_source_batch((("fallback.cpp", fallback),), strict=False)
        self.assertEqual(set(bindings["fallback.cpp"]["producers"]), {0x3000})

        unsuitable = synthetic_competing_results(newer="vmaddaz.xyzw")
        with self.assertRaises(ValueError):
            vu.audit_source_batch((("bad.cpp", unsuitable),), strict=False)

    def test_vcallmsr_uses_pinned_cmsar0_operand_and_rejects_drift(self):
        source = synthetic_vcallmsr()
        result = vu.correct_vcallmsr_source(source, vu.VCALLMSR_UNIT)
        self.assertIn("uint16_t instr_index = ctx->vu0_cmsar0 & 0x1FF;", result)
        self.assertNotIn("ctx->vi[27]", result)
        self.assertIn("instr_index << 3;", result)
        self.assertIn("ctx->in_delay_slot = true;", result)
        self.assertIn("ctx->in_delay_slot = false;", result)
        for broken in (source.replace("0x4a00d839", "0x4a00d838"),
                       source.replace("0x1FF", "0x1FE"),
                       source.replace("instr_index << 3", "instr_index << 2"),
                       source.replace("ctx->in_delay_slot = true;",
                                     "ctx->in_delay_slot = false;"),
                       source.replace("ctx->vu0_cmsar0 = GPR_U32(ctx, 4);",
                                     "ctx->vu0_cmsar0 = GPR_U32(ctx, 5);")):
            with self.assertRaises(ValueError):
                vu.correct_vcallmsr_source(broken, vu.VCALLMSR_UNIT)
        with self.assertRaises(ValueError):
            vu.correct_vcallmsr_source(source, "unrelated.cpp")

    def test_sticky_status_arithmetic_calls_result_flags_per_sub(self):
        source = (FUNCTION +
                  "    // 0x2000: 0x48c08000  ctc2.ni $zero, $vi16\n"
                  "    ctx->pc = 0x2000u;\n"
                  "    // 0x2004: 0x4b804d2c  vsub.xy $vf20, $vf9, $vf0\n"
                  "    { __m128 res = PS2_VSUB(ctx->vu0_vf[9], ctx->vu0_vf[0]); "
                  "ctx->vu0_vf[20] = res; }\n"
                  "    // 0x2008: 0x4b89452c  vsub.xy $vf20, $vf8, $vf9\n"
                  "    { __m128 res = PS2_VSUB(ctx->vu0_vf[8], ctx->vu0_vf[9]); "
                  "ctx->vu0_vf[20] = res; }\n"
                  "    // 0x2020: 0x48428000  cfc2.ni $v0, $vi16\n"
                  "    ctx->pc = 0x2020u;\n}\n")
        flags = {"slots": 0, "producers": {}, "consumers": {},
                 "status": {0x2004: 0xC, 0x2008: 0xC}}
        result = vu.prepare_source(source, "status.cpp", flags)
        self.assertEqual(result.count("drakengard::eeVu0ResultFlags("), 2)
        self.assertEqual(result.count("(void)drakengard::eeVu0ResultFlags(ctx, 0xcu, res);"), 2)

    def test_fpu_addsub_sites_rewrite_and_drift(self):
        source = synthetic_fpu_addsub()
        result = vu.prepare_source(source, "fpu.cpp")
        self.assertEqual(result.count("drakengard::eeFpuAddS("), 4)
        self.assertEqual(result.count("drakengard::eeFpuSubS("), 1)
        self.assertNotIn("FPU_ADD_S(", result)
        self.assertNotIn("FPU_SUB_S(", result)
        self.assertIn('#include "ee_vu0_ops.h"', result)
        for pc, word, _ in (
            (0x5000, fpu_s(0x00, 12, 2, 12), None),
            (0x5004, fpu_s(0x01, 12, 1, 12), None),
            (0x5008, fpu_s(0x18, 3, 1), None),
            (0x500c, fpu_s(0x1E, 4, 1), None),
            (0x5010, fpu_s(0x1C, 3, 0, 6), None),
        ):
            self.assertIn(f"// 0x{pc:x}: 0x{word:x}", result)
        broken_sources = (
            source.replace("ctx->f[12] = FPU_ADD_S(ctx->f[12], ctx->f[2])",
                           "ctx->f[13] = FPU_ADD_S(ctx->f[12], ctx->f[2])", 1),
            source.replace("FPU_ADD_S(ctx->f[3], ctx->f[1])",
                           "FPU_SUB_S(ctx->f[3], ctx->f[1])", 1),
            source.replace("0x5000:", "0x5004:", 1),
            source.replace("ctx->f[3], ctx->f[0]", "ctx->f[4], ctx->f[0]", 1),
            source.replace("FPU_MUL_S(ctx->f[4], ctx->f[1])",
                           "FPU_MUL_S(ctx->f[4], ctx->f[2])", 1),
        )
        for broken in broken_sources:
            with self.assertRaises(ValueError):
                vu.prepare_source(broken, "fpu.cpp")
        with self.assertRaises(ValueError):
            vu.prepare_source(result, "fpu.cpp")
        self.assertEqual(vu.prepare_source("// untouched\n", "fpu.cpp"), "// untouched\n")

    def test_vu_macro_ops_sites_rewrite_and_drift(self):
        source = synthetic_vu_macro_ops()
        result = vu.prepare_source(source, "vu.cpp")
        self.assertEqual(result.count("drakengard::eeVu0Divide("), 1)
        self.assertEqual(result.count("drakengard::eeVu0Rsqrt("), 1)
        self.assertEqual(result.count("drakengard::eeVu0Sqrt("), 1)
        self.assertEqual(result.count("drakengard::eeVu0Ftoi("), 3)
        self.assertEqual(result.count("drakengard::eeVu0Abs("), 1)
        self.assertEqual(result.count("drakengard::eeVu0Rnext(ctx, 1u, 8u)"), 1)
        self.assertEqual(result.count("drakengard::eeVu0ClipJudge("), 1)
        self.assertIn("0x3F800000u | (GPR_U32(ctx, 2) & 0x007FFFFFu)", result)
        self.assertIn('#include "ee_vu0_ops.h"', result)
        self.assertIn("_mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[0], "
                      "ctx->vu0_vf[0], _MM_SHUFFLE(0,0,0,3)))", result)
        self.assertIn("_mm_shuffle_ps(ctx->vu0_vf[4], ctx->vu0_vf[4], "
                      "_MM_SHUFFLE(0,0,0,0))", result)
        broken = (
            source.replace("0x4a063bbc", "0x4a063bbd", 1),
            source.replace("ctx->vu0_vf[7], ctx->vu0_vf[7], _MM_SHUFFLE(0,0,0,0)",
                           "ctx->vu0_vf[7], ctx->vu0_vf[7], _MM_SHUFFLE(0,0,0,1)", 1),
            source.replace("0x4a6403be", "0x4a6403bf", 1),
            source.replace("_MM_SHUFFLE(0,0,0,0))); ctx->vu0_q = (ft > 0.0f)",
                           "_MM_SHUFFLE(0,0,0,1))); ctx->vu0_q = (ft > 0.0f)", 1),
            source.replace("sqrtf(std::max(0.0f, ft))", "sqrtf(ft)", 1),
            source.replace("_mm_mul_ps(src, _mm_set1_ps(16.0f))",
                           "_mm_mul_ps(src, _mm_set1_ps(15.0f))", 1),
            source.replace("_mm_set_epi32(-1, -1, 0, 0)",
                           "_mm_set_epi32(-1, -1, -1, 0)", 1),
            source.replace("uint32_t feedback =", "uint32_t extra = 0; uint32_t feedback =", 1),
            source.replace("_mm_set1_epi32(static_cast<int32_t>(GPR_U32(ctx, 2)))",
                           "_mm_set1_epi32(static_cast<int32_t>(GPR_U32(ctx, 3)))", 1),
            source.replace("ctx->vu0_vf[10], ctx->vu0_vf[10], _MM_SHUFFLE(3,3,3,3)",
                           "ctx->vu0_vf[10], ctx->vu0_vf[10], _MM_SHUFFLE(2,2,2,2)", 1),
        )
        for index, fixture in enumerate(broken):
            with self.subTest(index=index):
                with self.assertRaises(ValueError):
                    vu.prepare_source(fixture, "vu.cpp")
        with self.assertRaises(ValueError):
            vu.prepare_source(result, "vu.cpp")

    def test_vu_qword_and_scalar_sites_rewrite_and_drift(self):
        source = synthetic_vu_qword_and_scalar()
        result = vu.prepare_source(source, "scalar.cpp")
        self.assertIn("drakengard::eeVu0QwordLoad(ctx, runtime, 1u, 1u, 15u, "
                      "false, true);", result)
        self.assertIn("drakengard::eeVu0QwordStore(ctx, runtime, 11u, 10u, 15u, "
                      "false, true);", result)
        self.assertIn("if (GPR_U64(ctx, 2) == 0) SET_GPR_U64(ctx, 9, "
                      "GPR_U64(ctx, 3));", result)
        self.assertIn("if (GPR_U64(ctx, 8) != 0) SET_GPR_U64(ctx, 3, "
                      "GPR_U64(ctx, 2));", result)
        self.assertEqual(result.count("drakengard::eeAdd32Overflow("), 1)
        self.assertEqual(result.count("drakengard::eeAdd64Overflow("), 1)
        self.assertIn("SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 2) + "
                      "(uint64_t)(int64_t)(int32_t)4294967232);", result)
        self.assertIn("SET_GPR_VEC(ctx, 2, READ128(((ADD32(GPR_U32(ctx, 5), 48)) "
                      "& ~0xFu)));", result)
        self.assertIn("WRITE128(((ADD32(GPR_U32(ctx, 4), 0)) & ~0xFu), "
                      "GPR_VEC(ctx, 2));", result)
        self.assertIn("ctx->vu0_vf[4] = _mm_castsi128_ps(READ128((("
                      "ADD32(GPR_U32(ctx, 5), 0)) & ~0xFu)));", result)
        self.assertIn("WRITE128(((ADD32(GPR_U32(ctx, 4), 0)) & ~0xFu), "
                      "_mm_castps_si128(ctx->vu0_vf[4]));", result)
        self.assertIn('#include "ee_vu0_ops.h"', result)
        # Static address hints use masked constants only when unaligned.
        aligned = instruction(0x5300, (0x1E << 26) | (5 << 21) | (2 << 16),
                              "lq", "SET_GPR_VEC(ctx, 2, FAST_READ128(0x3B0670u));")
        unaligned = instruction(0x5304, (0x1E << 26) | (5 << 21) | (2 << 16),
                                "lq", "SET_GPR_VEC(ctx, 2, FAST_READ128(0x3B0673u));")
        self.assertEqual(vu.prepare_source(aligned, "aligned.cpp"), aligned)
        masked = vu.prepare_source(unaligned, "unaligned.cpp")
        self.assertIn("FAST_READ128(0x3b0670u)", masked)
        broken = (
            source.replace("0x4be10b7c", "0x4be10b7d", 1),
            source.replace("ctx->vi[11]", "ctx->vi[10]", 1),
            source.replace("ctx->vi[1] = (ctx->vi[1] + 1)",
                           "ctx->vi[1] = (ctx->vi[1] + 2)", 1),
            source.replace("GPR_VEC(ctx, 3)", "GPR_VEC(ctx, 4)", 1),
            source.replace("4294967295", "4294967294", 1),
            source.replace("4294967232", "4294967231", 1),
            source.replace("GPR_S64(ctx, 13)", "GPR_S64(ctx, 14)", 1),
            source.replace("(int32_t)4294967295", "4294967295", 1),
        )
        for index, fixture in enumerate(broken):
            with self.subTest(index=index):
                with self.assertRaises(ValueError):
                    vu.prepare_source(fixture, "scalar.cpp")

    def test_no_input_access_before_opt_in(self):
        with patch.object(Path, "read_bytes", side_effect=AssertionError("input read")):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                vu.main(["unused-output"])

    def test_hash_guard_batch_validation_and_idempotence(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); source = root / "source"; source.mkdir()
            elf = root / "fixture.elf"; elf.write_bytes(b"synthetic-only-input")
            (source / vu.GRID_UNIT).write_text(synthetic_grid(), encoding="utf-8")
            (source / vu.ACTIVATION_UNIT).write_text(synthetic_activation(), encoding="utf-8")
            (source / vu.CLAMP_UNIT).write_text(synthetic_clamp(), encoding="utf-8")
            for name, first_pc in vu.ACTOR_CLAMPS.items():
                (source / name).write_text(synthetic_actor_clamp(first_pc), encoding="utf-8")
            vcallmsr_original = synthetic_vcallmsr()
            (source / vu.VCALLMSR_UNIT).write_text(vcallmsr_original, encoding="utf-8")
            (source / "other.cpp").write_text(FUNCTION + "ctx->vu0_vf[0] = f();\n}", encoding="utf-8")
            unchanged = FUNCTION + "    ctx->vu0_vf[1] = ctx->vu0_vf[0];\n}\n"
            (source / "unchanged.cpp").write_text(unchanged, encoding="utf-8")
            sqrt_original = FUNCTION + '    use_sqrt("wrong-source");\n}\n'
            (source / "sqrt_only.cpp").write_text(sqrt_original, encoding="utf-8")
            output = root / "build/prepared"
            with patch.object(vu, "ROOT", root), patch.object(vu, "expected", return_value="0" * 64):
                with patch.object(vu, "audit_source_batch", return_value={}):
                    with patch.object(vu, "correct_sqrt_sources",
                                      side_effect=lambda text: text.replace(
                                          "wrong-source", "correct-source")):
                        with self.assertRaises(ValueError):
                            vu.prepare(source, output, elf)
                        self.assertFalse(output.exists())
                        with patch.object(vu, "expected",
                                          return_value=hashlib.sha256(elf.read_bytes()).hexdigest()):
                            self.assertEqual(vu.prepare(source, output, elf), (9, 8))
                            self.assertFalse((output / "unchanged.cpp").exists())
                            self.assertEqual((source / "unchanged.cpp").read_text(), unchanged)
                            self.assertIn("correct-source",
                                          (output / "sqrt_only.cpp").read_text())
                            self.assertEqual((source / "sqrt_only.cpp").read_text(), sqrt_original)
                            self.assertIn(
                                "uint16_t instr_index = ctx->vu0_cmsar0 & 0x1FF;",
                                (output / vu.VCALLMSR_UNIT).read_text())
                            self.assertEqual(
                                (source / vu.VCALLMSR_UNIT).read_text(), vcallmsr_original)
                            stamp = (output / vu.GRID_UNIT).stat().st_mtime_ns
                            self.assertEqual(vu.prepare(source, output, elf), (9, 0))
                            self.assertEqual((output / vu.GRID_UNIT).stat().st_mtime_ns, stamp)
                            self.assertEqual((source / vu.GRID_UNIT).read_text(), synthetic_grid())
                            # An unchanged original is stale if it exists in sparse output.
                            (output / "unchanged.cpp").write_text("stale", encoding="utf-8")
                            with self.assertRaises(ValueError):
                                vu.prepare(source, output, elf)
                            (output / "unchanged.cpp").unlink()
                            with self.assertRaises(ValueError):
                                vu.prepare(source, root / "public", elf)
                            (source / vu.CLAMP_UNIT).write_text("broken", encoding="utf-8")
                            with self.assertRaises(ValueError):
                                vu.prepare(source, root / "build/broken-clamp", elf)
                            self.assertFalse((root / "build/broken-clamp").exists())
                            (source / vu.CLAMP_UNIT).unlink()
                            with self.assertRaises(ValueError):
                                vu.prepare(source, root / "build/missing-clamp", elf)
                            self.assertFalse((root / "build/missing-clamp").exists())
                            (source / vu.CLAMP_UNIT).write_text(synthetic_clamp(), encoding="utf-8")
                            for name, first_pc in vu.ACTOR_CLAMPS.items():
                                original_actor = synthetic_actor_clamp(first_pc)
                                (source / name).write_text(original_actor, encoding="utf-8")
                                (source / name).write_text("broken", encoding="utf-8")
                                bad_output = root / f"build/broken-{first_pc:x}"
                                with self.assertRaises(ValueError):
                                    vu.prepare(source, bad_output, elf)
                                self.assertFalse(bad_output.exists())
                                (source / name).write_text(original_actor, encoding="utf-8")
                            for name, first_pc in vu.ACTOR_CLAMPS.items():
                                (source / name).unlink()
                                missing_output = root / f"build/missing-{first_pc:x}"
                                with self.assertRaises(ValueError):
                                    vu.prepare(source, missing_output, elf)
                                self.assertFalse(missing_output.exists())
                                (source / name).write_text(
                                    synthetic_actor_clamp(first_pc), encoding="utf-8")
                            (source / vu.GRID_UNIT).write_text("broken", encoding="utf-8")
                            fresh = root / "build/fresh"
                            with self.assertRaises(ValueError):
                                vu.prepare(source, fresh, elf)
                            self.assertFalse(fresh.exists())


if __name__ == "__main__":
    unittest.main()
