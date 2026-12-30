import os
import re
import subprocess
import sys
import unittest
import tempfile
import tracemalloc
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tests"))
import mmi_isa_prepare as prep
from ee_mmi_isa_binding import find_chain, instructions, unique_chain
from run_ee_mmi_isa_test import _run_quietly
from test_ee_mmi_isa_inventory import run as run_inventory_tests


def encode(*, rs=0, rt=0, rd=0, sa=0, funct=0x09):
    return (0x1C << 26) | (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | funct


OPS = (
    ("PHMSBH", "phmsbh", encode(rs=17, rt=19, rd=21, sa=0x15), 0x9000),
    ("PMULTH", "pmulth", encode(rs=23, rt=25, rd=27, sa=0x1C), 0x9004),
    ("PMFHL.UW", "pmfhl.uw", encode(rd=22, sa=1, funct=0x30), 0x9008),
    ("PINTEH", "pinteh", encode(rs=16, rt=18, rd=20, sa=0x0A, funct=0x29), 0x900C),
    ("PMFHL.LH", "pmfhl.lh", encode(rd=24, sa=3, funct=0x30), 0x9010),
)


def miniature_body(kind, word):
    rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
    return {
        "PMULTH": (
            f"{{ auto a = GPR_VEC(ctx, {rs}); auto b = GPR_VEC(ctx, {rt}); "
            f"SET_GPR_U64(ctx, {rd}, _mm_madd_epi16(a, b)); }}"
        ),
        "PHMSBH": (
            f"{{ const int tweak = 0; auto a = GPR_VEC(ctx, {rs}); auto b = GPR_VEC(ctx, {rt}); "
            f"auto c = GPR_VEC(ctx, {rs}); auto d = GPR_VEC(ctx, {rt}); "
            f"SET_GPR_U64(ctx, {rd}, _mm_sub_epi16(_mm_add_epi16(a, b), "
            f"_mm_add_epi16(c, d))); (void)tweak; }}"
        ),
        "PMFHL.UW": f"SET_GPR_VEC(ctx, {rd}, PS2_PMFHL_UW(ctx->hi, ctx->lo));",
        "PMFHL.LH": f"SET_GPR_VEC(ctx, {rd}, PS2_PMFHL_LH(ctx->hi, ctx->lo));",
        "PINTEH": (
            f"SET_GPR_VEC(ctx, {rd}, PS2_PINTEH("
            f"GPR_VEC(ctx, {rs}), GPR_VEC(ctx, {rt})));"
        ),
    }[kind]


TEST_FINGERPRINTS = {
    kind: prep._hash_body(kind, miniature_body(kind, word), word, "synthetic fixture")
    for kind, _, word, _ in OPS
}


def block(kind, mnemonic, word, pc):
    return (
        f"// 0x{pc:x}: 0x{word:08x} {mnemonic} synthetic operands\n"
        f"ctx->pc = 0x{pc:x}u;\n"
        f"{miniature_body(kind, word)}\n"
    )


def sample():
    return "".join(block(*op) for op in OPS)


def prepare(text, name="synthetic.cpp"):
    return prep.prepare_text(text, name, fingerprints=TEST_FINGERPRINTS)


def strip_shuffle_block(pc, word, mnemonic, body):
    return (
        f"// 0x{pc:x}: 0x{word:08x} {mnemonic}\n"
        f"ctx->pc = 0x{pc:x}u;\n"
        f"{body}\n"
    )


def test_strip_shuffles():
    pexeh_name = "fn_0029484C_0x29484c.cpp"
    pexeh_body = (
        "SET_GPR_VEC(ctx, 9, _mm_shufflelo_epi16(_mm_shufflehi_epi16("
        "GPR_VEC(ctx, 9), _MM_SHUFFLE(2,3,0,1)), _MM_SHUFFLE(2,3,0,1)));"
    )
    psllvw_body = (
        "SET_GPR_VEC(ctx, 10, PS2_PSLLVW(GPR_VEC(ctx, 0), GPR_VEC(ctx, 10)));"
    )
    one_pair = "".join((
        strip_shuffle_block(0x295410, 0x70094e89, " pexeh       $t1, $t1", pexeh_body),
        strip_shuffle_block(
            0x295428, 0x700a5089, " psllvw      $t2, $t2, $zero", psllvw_body
        ),
    ))
    one_pair_fixed = prep._prepare_strip_shuffles(one_pair, pexeh_name)
    pexeh_call = "SET_GPR_VEC(ctx, 9, ps2_mmi_pexeh(GPR_VEC(ctx, 9)));"
    psllvw_call = "SET_GPR_VEC(ctx, 10, ps2_mmi_psllvw_zero(GPR_VEC(ctx, 10)));"
    if one_pair_fixed.count(pexeh_call) != 1 or one_pair_fixed.count(psllvw_call) != 1:
        raise AssertionError("single PEXEH/PSLLVW pair was not fully replaced")
    if prep._prepare_strip_shuffles(one_pair_fixed, pexeh_name) != one_pair_fixed:
        raise AssertionError("single strip-shuffle pair is not idempotent")

    psllvw_name = "fn_0029A180_0x29a180.cpp"
    psllvw_sites = (0x29b218, 0x29b230, 0x29b3c0, 0x29b3d4)
    psllvw_source = "".join(strip_shuffle_block(
        pc, 0x70094e89 if index % 2 == 0 else 0x700a5089,
        " pexeh       $t1, $t1" if index % 2 == 0 else " psllvw      $t2, $t2, $zero",
        pexeh_body if index % 2 == 0 else psllvw_body,
    ) for index, pc in enumerate(psllvw_sites))
    psllvw_fixed = prep._prepare_strip_shuffles(psllvw_source, psllvw_name)
    if psllvw_fixed.count(pexeh_call) != 2 or psllvw_fixed.count(psllvw_call) != 2:
        raise AssertionError("both PEXEH/PSLLVW pairs were not fully replaced")
    if prep._prepare_strip_shuffles(psllvw_fixed, psllvw_name) != psllvw_fixed:
        raise AssertionError("PSLLVW strip-shuffle preparation is not idempotent")

    def reject(text, name):
        try:
            prep._prepare_strip_shuffles(text, name)
        except ValueError:
            return
        raise AssertionError(f"accepted invalid strip-shuffle fixture: {name}")

    reject(one_pair.replace("0x70094e89", "0x70094e88", 1), pexeh_name)
    reject(one_pair.replace("GPR_VEC(ctx, 9)", "GPR_VEC(ctx, 8)", 1), pexeh_name)
    reject(one_pair.replace(
        strip_shuffle_block(0x295428, 0x700a5089,
                            " psllvw      $t2, $t2, $zero", psllvw_body), ""
    ), pexeh_name)
    reject("", pexeh_name)


def raw_block(mnemonic, word, pc, body):
    return (
        f"// 0x{pc:x}: 0x{word:08x} {mnemonic} synthetic\n"
        f"ctx->pc = 0x{pc:x}u;\n"
        f"{body}\n"
    )


def extra_mmi_block(mnemonic, word, pc, body):
    return raw_block(mnemonic, word, pc, body)


EXTRA_MMI_BODIES = {
    "PEXEW": (
        "SET_GPR_VEC(ctx, {rd}, PS2_PEXEW(GPR_VEC(ctx, {rt})));",
        "SET_GPR_VEC(ctx, {rd}, ps2_mmi_pexew(GPR_VEC(ctx, {rt})));",
    ),
    "PROT3W": (
        "SET_GPR_VEC(ctx, {rd}, _mm_shuffle_epi32(GPR_VEC(ctx, {rt}), "
        "_MM_SHUFFLE(0,3,2,1)));",
        "SET_GPR_VEC(ctx, {rd}, ps2_mmi_prot3w(GPR_VEC(ctx, {rt})));",
    ),
    "MADD": (
        "{{ uint64_t acc = Ps2HiLoToU64(ctx->hi, ctx->lo); int64_t prod = "
        "(int64_t)GPR_S32(ctx, {rs}) * (int64_t)GPR_S32(ctx, {rt}); "
        "int64_t result = acc + prod; ctx->lo = "
        "Ps2SignExt32ToU64((uint32_t)result); ctx->hi = "
        "Ps2SignExt32ToU64((uint32_t)(result >> 32)); {set}}}",
        "ps2_mmi_madd(ctx, {rs}, {rt}, {rd});",
    ),
}


def extra_mmi_blocks():
    pexew_word = encode(rs=0, rt=10, rd=9, sa=0x1E, funct=0x09)
    prot3w_word = encode(rs=0, rt=5, rd=2, sa=0x1F, funct=0x09)
    madd_word = encode(rs=19, rt=2, rd=16, sa=0, funct=0x00)
    madd_zero_word = encode(rs=2, rt=3, rd=0, sa=0, funct=0x00)
    set_rd = "SET_GPR_S32(ctx, {rd}, (int32_t)result); ".format(rd=16)
    source = "".join((
        extra_mmi_block("pexew", pexew_word, 0x9600,
                        EXTRA_MMI_BODIES["PEXEW"][0].format(rd=9, rt=10)),
        extra_mmi_block("prot3w", prot3w_word, 0x9604,
                        EXTRA_MMI_BODIES["PROT3W"][0].format(rd=2, rt=5)),
        extra_mmi_block("madd", madd_word, 0x9608,
                        EXTRA_MMI_BODIES["MADD"][0].format(rs=19, rt=2, rd=16, set=set_rd)),
        extra_mmi_block("madd", madd_zero_word, 0x960c,
                        EXTRA_MMI_BODIES["MADD"][0].format(rs=2, rt=3, rd=0, set="")),
    ))
    expected = "".join((
        extra_mmi_block("pexew", pexew_word, 0x9600,
                        EXTRA_MMI_BODIES["PEXEW"][1].format(rd=9, rt=10)),
        extra_mmi_block("prot3w", prot3w_word, 0x9604,
                        EXTRA_MMI_BODIES["PROT3W"][1].format(rd=2, rt=5)),
        extra_mmi_block("madd", madd_word, 0x9608,
                        EXTRA_MMI_BODIES["MADD"][1].format(rs=19, rt=2, rd=16)),
        extra_mmi_block("madd", madd_zero_word, 0x960c,
                        EXTRA_MMI_BODIES["MADD"][1].format(rs=2, rt=3, rd=0)),
    ))
    return source, expected


def test_extra_mmi_ops():
    source, expected = extra_mmi_blocks()
    prepared = prep.prepare_text(source, "extra-mmi.cpp")
    if expected not in prepared:
        raise AssertionError("extra MMI ops were not fully rewritten")
    includes, _ = prep._top_level_helper_includes(prepared, "extra-mmi")
    if len(includes) != 1 or min(includes) > prepared.index("ps2_mmi_pexew"):
        raise AssertionError("extra MMI helpers lack an early mmi_isa.h include")
    if prep.prepare_text(prepared, "extra-mmi-idempotent.cpp") != prepared:
        raise AssertionError("extra MMI preparation is not idempotent")
    crlf_source = source.replace("\n", "\r\n")
    crlf_prepared = prep.prepare_text(crlf_source, "extra-mmi-crlf.cpp")
    if '#include "mmi_isa.h" // mmi_isa_prepare\r\n' not in crlf_prepared:
        raise AssertionError("extra MMI CRLF include was not inserted with CRLF")
    if "\n" in crlf_prepared.replace("\r\n", ""):
        raise AssertionError("extra MMI CRLF source acquired mixed line endings")
    if prep.prepare_text(crlf_prepared, "extra-mmi-crlf-idempotent.cpp") != crlf_prepared:
        raise AssertionError("extra MMI CRLF preparation is not idempotent")
    def change_word(text, pc, word):
        return re.sub(rf"(?m)^(// 0x{pc:x}: )0x[0-9a-fA-F]+",
                      lambda match: match.group(1) + f"0x{word:08x}", text, count=1)
    malformed = (
        source.replace("PS2_PEXEW(GPR_VEC(ctx, 10))", "PS2_PEXEW(GPR_VEC(ctx, 11))", 1),
        source.replace("0x9600:", "0x9601:", 1),
        change_word(source, 0x9604,
                    encode(rs=0, rt=6, rd=2, sa=0x1F, funct=0x09)),
        change_word(source, 0x9608,
                    encode(rs=19, rt=2, rd=16, sa=1, funct=0x00)),
        source.replace("_MM_SHUFFLE(0,3,2,1)", "_MM_SHUFFLE(0,3,2,0)", 1),
        source.replace("SET_GPR_VEC(ctx, 2, _mm_shuffle_epi32",
                       "SET_GPR_VEC(ctx, 3, _mm_shuffle_epi32", 1),
        source.replace("GPR_S32(ctx, 19)", "GPR_S32(ctx, 20)", 1),
        source.replace("SET_GPR_S32(ctx, 16, (int32_t)result); ",
                       "SET_GPR_S32(ctx, 15, (int32_t)result); ", 1),
        source.replace("SET_GPR_S32(ctx, 16, (int32_t)result); ", "", 1),
    )
    for index, fixture in enumerate(malformed):
        try:
            prep.prepare_text(fixture, f"extra-malformed-{index}.cpp")
        except ValueError:
            continue
        raise AssertionError(f"malformed extra MMI fixture {index} was accepted")


def prepared_block(kind, mnemonic, word, pc, body=None):
    if body is None:
        rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        if kind == "PMULTH":
            body = f"ps2_mmi_pmulth(ctx, {rs}, {rt}, {rd});"
        elif kind == "PMFHL.UW":
            body = f"SET_GPR_VEC(ctx, {rd}, ps2_mmi_pmfhl_uw(ctx));"
        else:
            raise AssertionError(f"no prepared helper template for {kind}")
    return (
        f"// 0x{pc:x}: 0x{word:08x} {mnemonic} synthetic operands\n"
        f"ctx->pc = 0x{pc:x}u;\n{body}\n"
    )


def compile_prepared_cases(cmake, build_directory, build_type, configuration_types):
    if not cmake:
        return
    r0_word = encode(rs=7, rt=8, rd=0, sa=0x1C)
    extra_source, _ = extra_mmi_blocks()
    mixed = (block("PMULTH", "pmulth", OPS[1][2], OPS[1][3]) + prepared_block(
        "PMFHL.UW", "pmfhl.uw", OPS[2][2], OPS[2][3]
    ) + extra_source)
    cases = {
        "missing-header": ("", block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])),
        "existing-header": ('#include "mmi_isa.h"\n',
                            block("PMFHL.UW", "pmfhl.uw", OPS[2][2], OPS[2][3])),
        "duplicate-headers": ('#include "mmi_isa.h"\n#include <mmi_isa.h>\n',
                              block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])),
        "disabled-header": ("#if 0\n#include \"mmi_isa.h\"\n#endif\n",
                            block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])),
        "conditional-header": ("#ifdef ENABLE_MMI_HELPERS\n#include \"mmi_isa.h\"\n#endif\n",
                               block("PMFHL.UW", "pmfhl.uw", OPS[2][2], OPS[2][3])),
        "rd-zero": ("", block("PMULTH", "pmulth", r0_word, 0x9500)),
        "mixed-raw-prepared": ("", mixed),
        "literal-directives": (
            'const char* raw_include = R"mmi(\n#include "mmi_isa.h"\n)mmi";\n'
            '/*\n#include "mmi_isa.h"\n*/\n',
            block("PMULTH", "pmulth", OPS[1][2], OPS[1][3]),
        ),
        "no-replacement": ("", '#include "ps2_runtime.h"\nvoid untouched(R5900Context*) {}\n'),
    }
    order_macros = (
        "#define MMI_ORDERING_TEST_MACRO 17\n"
        "#define MMI_PREPARED_HELPER_EXPECTED\n"
    )
    macros = (
        "#define GPR_VEC(ctx, n) ((n) == 0 ? _mm_setzero_si128() : (ctx)->r[n])\n"
        "#define SET_GPR_VEC(ctx, n, value) ((ctx)->r[n] = (value))\n"
        "#define SET_GPR_U64(ctx, n, value) ((void)(value))\n"
    )
    compile_dir = Path(build_directory) / "mmi_isa_prepare_compile"
    regeneration_trigger = compile_dir / "regenerate.txt"
    prepared_sources = {}
    for label, (prefix, body) in cases.items():
        fixture = order_macros + prefix + macros + "\nvoid compile_case(R5900Context* ctx) {\n" + body + "}\n"
        if label == "missing-header":
            fixture = fixture.replace("\n", "\r\n")
        if label == "no-replacement":
            fixture = body
        prepared = prepare(fixture, label + ".cpp")
        if label == "no-replacement":
            if prepared != fixture:
                raise AssertionError("no-op source was modified")
        else:
            includes, _ = prep._top_level_helper_includes(prepared, label)
            if not includes or min(includes) > prepared.index("void compile_case"):
                raise AssertionError(f"{label}: helper include is not unconditional before its use")
            if label == "literal-directives" and not all(
                item in prepared for item in (prefix, order_macros, macros)
            ):
                raise AssertionError("include-like raw string/comment text was changed")
        if prepare(prepared, label + "-idempotent.cpp") != prepared:
            raise AssertionError(f"{label}: preparation is not idempotent")
        prepared_sources[label] = prepared
        (compile_dir / f"{label}.cpp").write_text(prepared, encoding="utf-8")

    configurations = ["Debug", "Release"] if configuration_types else [build_type or "Debug"]
    for config in configurations:
        command = [cmake, "--build", build_directory, "--target", "ee_mmi_isa_prepared_compile"]
        if configuration_types:
            command.extend(["--config", config])
        if config == configurations[0]:
            probe = compile_dir / "literal-directives.cpp"
            probe.write_text("#error MMI_PREPARED_SOURCE_PROBE\n", encoding="utf-8")
            invalid_trigger = uuid.uuid4().hex
            regeneration_trigger.write_text(invalid_trigger + "\n", encoding="utf-8")
            result = subprocess.run(command, capture_output=True, text=True)
            output = result.stdout + result.stderr
            if result.returncode == 0 or "MMI_PREPARED_SOURCE_PROBE" not in output:
                raise AssertionError(
                    "regenerated CMake build did not compile the deliberately invalid fixture:\n"
                    + output
                )
            configured_trigger = (compile_dir / "configured-trigger.txt").read_text(encoding="utf-8").strip()
            if configured_trigger != invalid_trigger:
                raise AssertionError("CMake build did not regenerate after the fixture was written")
            for label, prepared in prepared_sources.items():
                (compile_dir / f"{label}.cpp").write_text(prepared, encoding="utf-8")
            restored_trigger = uuid.uuid4().hex
            regeneration_trigger.write_text(restored_trigger + "\n", encoding="utf-8")
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(
                f"{config} CMake build of preparer output failed:\n{result.stdout}{result.stderr}"
            )
        if config == configurations[0] and configured_trigger != restored_trigger:
            configured_trigger = (compile_dir / "configured-trigger.txt").read_text(
                encoding="utf-8"
            ).strip()
            if configured_trigger != restored_trigger:
                raise AssertionError("CMake did not regenerate after restoring prepared source")


def must_reject(text, name, message=None):
    try:
        prepare(text, name)
    except ValueError as error:
        if message and message not in str(error):
            raise AssertionError(f"{name}: rejection did not explain {message!r}: {error}")
        return
    raise AssertionError(f"accepted invalid fixture: {name}")


def assert_private_diagnostics_sanitized():
    private_name = "private_function_0xDEADBEEF.cpp"
    with tempfile.TemporaryDirectory(prefix="mmi-private-diagnostics-") as directory:
        root = Path(directory)
        source = root / private_name
        source.write_text("// 0xDEADBEEF: 0xdeadbeef pmulth synthetic\n", encoding="utf-8")

        manifest = root / "sources.txt"
        manifest.write_text(f"{source}|{root / 'overlay.cpp'}\n", encoding="utf-8")
        prepare_result = subprocess.run(
            [sys.executable, str(ROOT / "scripts/mmi_isa_prepare.py"),
             str(manifest), str(root / "prepared.txt"), "0", "0", "0", "0", "0"],
            capture_output=True, text=True,
        )
        if (prepare_result.returncode != 2 or prepare_result.stdout or
                prepare_result.stderr.strip() !=
                "MMI preparation failed: invalid source or inventory"):
            raise AssertionError("preparer CLI did not return a generic failure")
        if any(value in prepare_result.stderr for value in (private_name, "DEADBEEF", "Traceback")):
            raise AssertionError("preparer CLI exposed private-shaped diagnostics")

        binding_result = subprocess.run(
            [sys.executable, str(ROOT / "tests/run_ee_mmi_isa_test.py"), str(root)],
            capture_output=True, text=True,
        )
        if (binding_result.returncode != 1 or binding_result.stdout or
                binding_result.stderr.strip() != "Local MMI binding validation failed"):
            raise AssertionError("binding test CLI did not return a generic failure")
        if any(value in binding_result.stderr for value in (private_name, "DEADBEEF", "Traceback")):
            raise AssertionError("binding test CLI exposed private-shaped diagnostics")

        words_and_kinds = (
            ("PMULTH", "pmulth", OPS[1][2], "ps2_mmi_pmulth"),
            ("PHMSBH", "phmsbh", OPS[0][2], "ps2_mmi_phmsbh"),
            ("PMFHL.UW", "pmfhl.uw", OPS[2][2], "ps2_mmi_pmfhl_uw"),
            ("PMFHL.LH", "pmfhl.lh", OPS[4][2], "ps2_mmi_pmfhl_lh"),
            ("PINTEH", "pinteh", OPS[3][2], "ps2_mmi_pinteh"),
        )
        prepared_lines = ['#include "mmi_isa.h"\n']
        for kind, mnemonic, word, helper in words_and_kinds:
            pc = 0xA000 + len(prepared_lines) * 4
            rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
            if kind in ("PMULTH", "PHMSBH"):
                call = f"{helper}(ctx, {rs}, {rt}, {rd});"
            elif kind in ("PMFHL.UW", "PMFHL.LH"):
                call = f"SET_GPR_VEC(ctx, {rd}, {helper}(ctx));"
            else:
                call = (
                    f"SET_GPR_VEC(ctx, {rd}, {helper}(GPR_VEC(ctx, {rs}), "
                    f"GPR_VEC(ctx, {rt})));"
                )
            prepared_lines.extend((
                f"// 0x{pc:x}: 0x{word:08x} {mnemonic} synthetic\n",
                f"ctx->pc = 0x{pc:x}u;\n",
                call + "\n",
            ))
        lift_dir = root / "valid-local-lift"
        lift_dir.mkdir()
        (lift_dir / private_name).write_text("".join(prepared_lines), encoding="utf-8")
        compiler_env = os.environ.copy()
        compiler_env["CXX"] = sys.executable
        compile_result = subprocess.run(
            [sys.executable, str(ROOT / "tests/run_ee_mmi_isa_test.py"), str(lift_dir)],
            capture_output=True, text=True, env=compiler_env,
        )
        if (compile_result.returncode != 1 or compile_result.stdout or
                compile_result.stderr.strip() != "Local MMI binding compilation failed"):
            raise AssertionError("binding CLI leaked compiler failure diagnostics")
        if any(value in compile_result.stderr
               for value in (private_name, "DEADBEEF", "Traceback", "unrecognized arguments")):
            raise AssertionError("binding CLI exposed compiler/source details")

    try:
        _run_quietly(
            [sys.executable, "-c",
             "import sys; print('PRIVATE_RUNTIME_SENTINEL'); sys.exit(7)"],
            "synthetic operation", 10,
        )
    except RuntimeError as error:
        if str(error) != "Local MMI synthetic operation failed":
            raise AssertionError("subprocess failure was not reduced to a generic operation error")
    else:
        raise AssertionError("failing synthetic subprocess was accepted")


def main():
    run_inventory_tests()
    test_strip_shuffles()
    test_extra_mmi_ops()
    assert_private_diagnostics_sanitized()
    try:
        prep.PRODUCTION_FINGERPRINTS["PMULTH"] = "0" * 64
    except TypeError:
        pass
    else:
        raise AssertionError("production fingerprint allowlist is mutable")

    original = sample()
    changed = prepare(original)
    for expected in (
        "ps2_mmi_phmsbh(ctx, 17, 19, 21);",
        "ps2_mmi_pmulth(ctx, 23, 25, 27);",
        "SET_GPR_VEC(ctx, 22, ps2_mmi_pmfhl_uw(ctx));",
        "SET_GPR_VEC(ctx, 24, ps2_mmi_pmfhl_lh(ctx));",
        "ps2_mmi_pinteh(GPR_VEC(ctx, 16), GPR_VEC(ctx, 18))",
    ):
        if expected not in changed:
            raise AssertionError(f"prepared operation missing: {expected}")
    if prepare(changed) != changed:
        raise AssertionError("prepared helper calls are not idempotent")

    alias_word = encode(rs=5, rt=6, rd=6, sa=0x1C)
    zero_word = encode(rs=7, rt=8, rd=0, sa=0x1C)
    for word, expected in ((alias_word, "ps2_mmi_pmulth(ctx, 5, 6, 6);"),
                           (zero_word, "ps2_mmi_pmulth(ctx, 7, 8, 0);")):
        if expected not in prepare(block("PMULTH", "pmulth", word, 0x9100)):
            raise AssertionError("valid alias or Rd=0 was rejected")

    ph_alias = encode(rs=5, rt=6, rd=6, sa=0x15)
    ph_zero = encode(rs=7, rt=8, rd=0, sa=0x15)
    for word, expected in ((ph_alias, "ps2_mmi_phmsbh(ctx, 5, 6, 6);"),
                           (ph_zero, "ps2_mmi_phmsbh(ctx, 7, 8, 0);")):
        if expected not in prepare(block("PHMSBH", "phmsbh", word, 0x9104)):
            raise AssertionError("valid PHMSBH alias or Rd=0 was rejected")

    ph_word = OPS[0][2]
    ph_block = block("PHMSBH", "phmsbh", ph_word, OPS[0][3])
    malformed = (
        ph_block.replace("phmsbh", "unknown", 1),
        ph_block.replace("ctx->pc = 0x9000u", "ctx->pc = 0x9004u", 1),
        ph_block.replace("GPR_VEC(ctx, 17)", "GPR_VEC(ctx, 18)", 1),
        ph_block.replace("GPR_VEC(ctx, 17)", "GPR_VEC(ctx, 17)", 1).replace(
            "GPR_VEC(ctx, 19)", "GPR_VEC(ctx, 20)", 1
        ),
        ph_block.replace("_mm_sub_epi16", "_mm_add_epi16", 1),
        ph_block.replace("tweak = 0", "tweak = 1", 1),
        ph_block.replace("SET_GPR_U64", "mark: SET_GPR_U64", 1),
        ph_block.replace("; }\n", "; runtime->extra(); }\n", 1),
        ph_block.replace(";\n", "; runtime->extra();\n", 1),
        ph_block.replace("tweak = 0", "tweak = {0}", 1),
        ph_block.replace("; (void)tweak; }\n", "; (void)tweak; \n", 1),
        ph_block + "}\n",
        ph_block.replace("0x7233", "0x7633", 1),
        ph_block.replace("0x9000:", "0x9001:", 1),
    )
    for index, fixture in enumerate(malformed):
        must_reject(fixture, f"malformed-{index}")

    # A supported encoding with a mismatched mnemonic and reserved PMFHL bits both fail closed.
    must_reject(block("PMULTH", "phmsbh", OPS[1][2], OPS[1][3]), "mnemonic-opcode-mismatch")
    reserved = encode(rs=1, rd=2, sa=1, funct=0x30)
    must_reject(block("PMFHL.UW", "pmfhl.uw", reserved, 0x9200), "reserved-pmfhl")
    duplicate_input = (
        '#include "mmi_isa.h"\n#include <mmi_isa.h>\n'
        + prepared_block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])
    )
    duplicate_header = prepare(duplicate_input, "duplicate-helper-header")
    if not duplicate_header.startswith('#include "mmi_isa.h"\n'):
        raise AssertionError("existing unconditional helper include was not preserved")

    target = block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])
    continued_macro = "#define MMI_CONTINUED(x) \\\n    ((x) + 1)\n"
    must_reject(
        continued_macro + target,
        "continued-macro-before-insertion",
        "backslash-newline splice",
    )
    must_reject(
        "#pragma pack(push, 1)\n#ifdef MMI_UNPACK\n#pragma pack(pop)\n#endif\n" + target,
        "conditional-pack-pop-before-insertion",
        "conditional #pragma pack",
    )
    must_reject(
        "#pragma pack(1)\n#ifdef MMI_DEFAULT_PACK\n#pragma pack()\n#endif\n" + target,
        "conditional-pack-reset-before-insertion",
        "conditional #pragma pack",
    )
    must_reject(
        "#pragma pack(push, 1)\n" + target,
        "active-pack-before-insertion",
        "#pragma pack state is active",
    )
    for index, suffix in enumerate((" ", "\t")):
        continued_macro = f"#define MMI_CONTINUED(x) \\{suffix}\r\n    ((x) + 1)\r\n"
        must_reject(
            continued_macro + target.replace("\n", "\r\n"),
            f"continued-macro-trailing-{index}",
            "backslash-newline splice",
        )
        spliced_comment_include = f'// old \\{suffix}\r\n#include "mmi_isa.h"\r\n'
        includes, _ = prep._top_level_helper_includes(
            spliced_comment_include, f"spliced-comment-{index}"
        )
        if includes:
            raise AssertionError(
                "include detection counted a directive swallowed by a line-comment splice"
            )
        must_reject(
            spliced_comment_include + target.replace("\n", "\r\n"),
            f"spliced-comment-before-insertion-{index}",
            "backslash-newline splice",
        )
        must_reject(
            f"#define MMI_COMMENT_SPLICE 1 // note \\{suffix}\r\n 2\r\n"
            + target.replace("\n", "\r\n"),
            f"continued-comment-macro-before-insertion-{index}",
            "backslash-newline splice",
        )
    for index, suffix in enumerate(("\f", "\v")):
        for newline in ("\n", "\r\n"):
            label = f"control-whitespace-{index}-{len(newline)}"
            target_lines = target.replace("\n", newline)
            continued_macro = (
                f"#define MMI_CONTINUED(x) \\{suffix}{newline}"
                f"    ((x) + 1){newline}"
            )
            must_reject(
                continued_macro + target_lines,
                f"continued-macro-{label}",
                "backslash-newline splice",
            )
            spliced_comment_include = (
                f'// old \\{suffix}{newline}#include "mmi_isa.h"{newline}'
            )
            includes, _ = prep._top_level_helper_includes(
                spliced_comment_include, f"spliced-comment-{label}"
            )
            if includes:
                raise AssertionError(
                    "include detection counted a directive swallowed by a line-comment splice"
                )
            must_reject(
                spliced_comment_include + target_lines,
                f"spliced-comment-before-insertion-{label}",
                "backslash-newline splice",
            )

    raw_control = (
        'const char* raw_controls = R"mmi(prefix\\\f\v\n'
        '#include "mmi_isa.h"\n)mmi";\n'
    )
    raw_prepared = prepare(raw_control + target, "raw-control-whitespace.cpp")
    if raw_control not in raw_prepared:
        raise AssertionError("form-feed/vertical-tab raw string content was changed")
    raw_includes, _ = prep._top_level_helper_includes(raw_prepared, "raw-control-whitespace")
    if len(raw_includes) != 1:
        raise AssertionError("include-like raw string text was counted as a helper include")

    crlf_prepared = prepare(target.replace("\n", "\r\n"), "crlf-target.cpp")
    if '#include "mmi_isa.h" // mmi_isa_prepare\r\n' not in crlf_prepared:
        raise AssertionError("CRLF source did not preserve line endings for inserted include")
    if "\n" in crlf_prepared.replace("\r\n", ""):
        raise AssertionError("CRLF source acquired mixed line endings")
    if prepare(crlf_prepared, "crlf-target-idempotent.cpp") != crlf_prepared:
        raise AssertionError("CRLF prepared source is not idempotent")

    for mnemonic in ("phmsbh", "pmulth", "pmfhl.uw", "pmfhl.lh", "pinteh"):
        annotation = next(line for line in original.splitlines(keepends=True) if mnemonic in line)
        must_reject(original.replace(annotation, "", 1), f"missing-{mnemonic}-annotation")

    unrelated = (
        "// 0x9300: 0x70000030 pmfhl.w synthetic\n",
        "// 0x9304: 0x24020001 addiu synthetic\n",
    )
    for item in unrelated:
        if prepare(item) != item:
            raise AssertionError("unrelated instruction was rewritten")

    shared_intrinsics = """// 0x9310: 0x70421909 pmaddh synthetic
ctx->pc = 0x9310u;
{ GPR_VEC(ctx, 1); GPR_VEC(ctx, 2); SET_GPR_U64(ctx, 3, _mm_madd_epi16(0, 0)); }
// 0x9314: 0x70421948 psubuh synthetic
ctx->pc = 0x9314u;
{ GPR_VEC(ctx, 1); GPR_VEC(ctx, 2); SET_GPR_VEC(ctx, 3, _mm_sub_epi16(0, 0)); }
"""
    if prep.prepare_text(shared_intrinsics) != shared_intrinsics:
        raise AssertionError("unrelated PMADDH/PSUBUH shared intrinsics were counted as targets")
    if prepare(original + shared_intrinsics) != prepare(original) + shared_intrinsics:
        raise AssertionError("shared intrinsics changed target inventory beside valid MMI records")
    must_reject(
        block("PMULTH", "pmulth", OPS[1][2], OPS[1][3]).replace(
            "// 0x9004: ", "// 0x9004 "
        ),
        "malformed-target-annotation",
    )
    missing_target = block("PMULTH", "pmulth", OPS[1][2], OPS[1][3])
    missing_target = missing_target.splitlines(keepends=True)[1:]
    must_reject("".join(missing_target), "missing-target-annotation")
    must_reject(
        "".join(missing_target).replace(
            "_mm_madd_epi16(a, b)", "_mm_madd_epi16(a, { b })", 1
        ),
        "malformed-unannotated-target",
    )
    must_reject("".join(missing_target) + "runtime->extra();\n",
                "unannotated-target-extra-statement")

    with tempfile.TemporaryDirectory(prefix="mmi-prepare-") as directory:
        root = Path(directory)
        source = root / "synthetic.cpp"
        source.write_text(block("PMULTH", "pmulth", OPS[1][2], OPS[1][3]), encoding="utf-8")
        destination = root / "overlay/synthetic.cpp"
        if prep.prepare_file(source, destination, fingerprints=TEST_FINGERPRINTS) != destination:
            raise AssertionError("test-only injected fingerprints did not prepare file")
        stale = "stale overlay content\n"
        destination.write_text(stale, encoding="utf-8")
        prep.prepare_file(source, destination, fingerprints=TEST_FINGERPRINTS)
        if destination.read_text(encoding="utf-8") != prepare(source.read_text(encoding="utf-8")):
            raise AssertionError("stale same-path output was not refreshed")
        destination.unlink()
        prep.prepare_file(source, destination, fingerprints=TEST_FINGERPRINTS)
        if not destination.is_file() or destination.read_text(encoding="utf-8") != prepare(
            source.read_text(encoding="utf-8")
        ):
            raise AssertionError("missing current prepared output was not regenerated")

    # Synthetic dependency discovery remains independent of any private lift data.
    mul = encode(rs=5, rt=6, rd=7, sa=0x1C)
    uw = encode(rd=8, sa=1, funct=0x30)
    pin = encode(rs=8, rt=7, rd=9, sa=0x0A, funct=0x29)
    chain_text = "".join((
        block("PMULTH", "pmulth", mul, 0x9400),
        block("PMFHL.UW", "pmfhl.uw", uw, 0x9404),
        block("PINTEH", "pinteh", pin, 0x9408),
    ))
    chain_records = instructions(prepare(chain_text), "chain.cpp")
    if len(unique_chain(chain_records, ("PMULTH", "PMFHL.UW", "PINTEH"), "chain")) != 3:
        raise AssertionError("synthetic chain discovery failed")

    doubled = chain_text + "".join((
        block("PMULTH", "pmulth", mul, 0x9410),
        block("PMFHL.UW", "pmfhl.uw", uw, 0x9414),
        block("PINTEH", "pinteh", pin, 0x9418),
    ))
    doubled_records = instructions(prepare(doubled), "ambiguous.cpp")
    try:
        unique_chain(doubled_records, ("PMULTH", "PMFHL.UW", "PINTEH"), "ambiguous")
    except ValueError:
        pass
    else:
        raise AssertionError("ambiguous chain was accepted")

    count = 12000
    large_source = "".join(
        f"// 0x{i * 4:x}: 0x24000000 addiu synthetic {i}\nbody_{i}\n"
        for i in range(count)
    )
    tracemalloc.start()
    large_records = instructions(large_source, "large synthetic unit")
    _, peak = tracemalloc.get_traced_memory()
    tracemalloc.stop()
    if len(large_records) != count or "".join(x["body"] for x in large_records) != large_source:
        raise AssertionError("large instruction scan lost exact boundaries")
    if peak > 32 * 1024 * 1024:
        raise AssertionError(f"instruction scan used excessive memory: {peak} bytes")
    cmake = sys.argv[1] if len(sys.argv) > 1 else None
    build_directory = sys.argv[2] if len(sys.argv) > 2 else None
    build_type = sys.argv[3] if len(sys.argv) > 3 else ""
    configuration_types = sys.argv[4] if len(sys.argv) > 4 else ""
    compile_prepared_cases(cmake, build_directory, build_type, configuration_types)
    print("Strict MMI preparation shape/opcode/idempotence checks passed")


class MmiPrepareContractTests(unittest.TestCase):
    def test_preparation_contracts(self):
        original_argv = sys.argv
        sys.argv = [original_argv[0]]
        try:
            main()
        finally:
            sys.argv = original_argv


if __name__ == "__main__":
    main()
