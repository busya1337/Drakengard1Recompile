"""Compile freshly prepared local MMI bindings; never launches the game."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tests"))
from ee_mmi_isa_binding import instructions, operation_end
from mmi_isa_prepare import prepare_text


def _run_quietly(command, operation, timeout):
    try:
        return subprocess.run(
            command, check=True, timeout=timeout, capture_output=True,
            text=True, encoding="utf-8", errors="replace",
        )
    except subprocess.TimeoutExpired:
        raise RuntimeError(f"Local MMI {operation} timed out") from None
    except (OSError, subprocess.SubprocessError):
        raise RuntimeError(f"Local MMI {operation} failed") from None


LEFT = (-32768, 32767, -3, 5, -7, 11, -13, 17)
RIGHT = (-32768, 2, 4, -6, 8, -10, 12, -14)
ORDER = ("PMULTH", "PHMSBH", "PMFHL.UW", "PMFHL.LH", "PINTEH")


def pick_operations(lift_dir):
    candidates = {kind: [] for kind in ORDER}
    for source in sorted(Path(lift_dir).glob("*.cpp")):
        raw = source.read_text(encoding="utf-8")
        # Always prepare the current source. Never execute an overlay selected by
        # a stale manifest; source edits therefore cannot silently test old code.
        prepared = prepare_text(raw, source.name)
        for record in instructions(prepared, source.name):
            if record["kind"] in candidates and operation_end(record) is not None:
                candidates[record["kind"]].append((source.name, prepared, record))
    missing = [kind for kind, options in candidates.items() if not options]
    if missing:
        raise ValueError(f"Local lift has no complete prepared binding for {', '.join(missing)}")
    return {kind: options[0] for kind, options in candidates.items()}


def fields(record):
    word = record["word"]
    return (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31


def packed(low, high):
    return ((high & 0xFFFFFFFF) << 32) | (low & 0xFFFFFFFF)


def include_dirs(private_header_dir=None, root=ROOT):
    private_header_dir = Path(private_header_dir) if private_header_dir else \
        root / "build/native/private_headers"
    if not (private_header_dir / "runtime/ps2_vu1.h").is_file():
        raise RuntimeError(
            f"MMI private header directory must contain runtime/ps2_vu1.h: {private_header_dir}"
        )
    return [root / "native/runner", private_header_dir,
            root / "tools/ps2recomp/ps2xRuntime/include",
            root / "tools/ps2recomp/ps2xRuntime/src/lib",
            root / "tools/ps2recomp/ps2xIOP/include"]


def force_include_options(private_header_dir, compiler_id="Clang"):
    header = (Path(private_header_dir) / "runtime/ps2_vu1.h").as_posix()
    if compiler_id == "MSVC":
        return [f"/FI{header}"]
    return ["-include", header]


def run(lift_dir, private_header_dir=None):
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    chosen = pick_operations(lift_dir)
    functions, checks = [], []
    for number, kind in enumerate(ORDER):
        source_name, prepared, record = chosen[kind]
        start = record["marker"].start()
        end = start + operation_end(record)
        body = prepared[start:end]
        if body.count("ctx->pc =") != 1:
            raise ValueError(f"{source_name}: {kind} binding has no unique PC assignment")
        fn = f"binding_{number}"
        functions.append(f"static void {fn}(R5900Context* ctx) {{\n{body}\n}}\n")
        rs, rt, rd = fields(record)
        setup = []
        if rs:
            setup.append(f"std::memcpy(&ctx.r[{rs}], left, sizeof(left));")
        if rt and rt != rs:
            setup.append(f"std::memcpy(&ctx.r[{rt}], right, sizeof(right));")
        if kind in ("PMULTH", "PHMSBH"):
            left_values = LEFT if rs else (0,) * 8
            right_values = (left_values if rt == rs and rt else
                            RIGHT if rt else (0,) * 8)
            products = [
                left_values[i] * right_values[i]
                for i in range(8)
            ]
            if kind == "PMULTH":
                lanes = [products[i] & 0xFFFFFFFF for i in (0, 2, 4, 6)]
                banks = [packed(products[i], products[i + 1])
                         for i in (0, 2, 4, 6)]
            else:
                lanes = [(products[i + 1] - products[i]) & 0xFFFFFFFF
                         for i in (0, 2, 4, 6)]
                banks = [packed(products[i + 1] - products[i], ~products[i + 1])
                         for i in (0, 2, 4, 6)]
            if rd == 0:
                lanes = [0, 0, 0, 0]
            expected_register = ", ".join(f"0x{x:08x}u" for x in lanes)
            expected_banks = ", ".join(f"0x{x & 0xffffffffffffffff:016x}ull" for x in banks)
            checks.append(f"""
    {{
        R5900Context ctx{{}};
        alignas(16) int16_t left[8] = {{{', '.join(map(str, LEFT))}}};
        alignas(16) int16_t right[8] = {{{', '.join(map(str, RIGHT))}}};
        {' '.join(setup)}
        binding_{number}(&ctx);
        alignas(16) uint32_t actual[4];
        std::memcpy(actual, &ctx.r[{rd}], sizeof(actual));
        check(actual[0] == {expected_register.split(', ')[0]} &&
              actual[1] == {expected_register.split(', ')[1]} &&
              actual[2] == {expected_register.split(', ')[2]} &&
              actual[3] == {expected_register.split(', ')[3]},
              "{kind} actual translated destination");
        check(std::array{{ctx.lo, ctx.hi, ctx.lo1, ctx.hi1}} ==
              std::array<uint64_t, 4>{{{expected_banks}}},
              "{kind} actual translated banks");
    }}
""")
        elif kind.startswith("PMFHL"):
            banks = (0x1234567887654321, 0xABCDEF0198765432,
                     0xFEEDFACE13572468, 0x80000000FFFFFFFF)
            lanes = ([value >> 32 & 0xFFFFFFFF for value in banks]
                     if kind == "PMFHL.UW" else
                     [half for value in banks for half in
                      (value & 0xFFFF, (value >> 32) & 0xFFFF)])
            if rd == 0:
                lanes = [0] * len(lanes)
            expected = ", ".join(f"0x{x:08x}u" for x in lanes) if kind == "PMFHL.UW" else \
                ", ".join(f"0x{x:04x}u" for x in lanes)
            checks.append(f"""
    {{
        R5900Context ctx{{}};
        ctx.lo = 0x{banks[0]:016x}ull; ctx.hi = 0x{banks[1]:016x}ull;
        ctx.lo1 = 0x{banks[2]:016x}ull; ctx.hi1 = 0x{banks[3]:016x}ull;
        binding_{number}(&ctx);
        {'alignas(16) uint32_t' if kind == 'PMFHL.UW' else 'alignas(16) uint16_t'} actual[{len(lanes)}];
        std::memcpy(actual, &ctx.r[{rd}], sizeof(actual));
        check(std::array<{('uint16_t, 8' if kind == 'PMFHL.LH' else 'uint32_t, 4')}>{{{', '.join('actual[' + str(i) + ']' for i in range(len(lanes)))}}} ==
              std::array<{('uint16_t, 8' if kind == 'PMFHL.LH' else 'uint32_t, 4')}>{{{expected}}}, "{kind} actual translated reader");
    }}
""")
        else:
            input_a = (0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17)
            input_b = (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27)
            input_b = input_a if rt == rs and rt else input_b
            out = [input_b[2*i] if rt else 0 for i in range(4)]
            out = [lane for i in range(4) for lane in
                   (out[i], input_a[2*i] if rs else 0)]
            if rd == 0:
                out = [0] * 8
            checks.append(f"""
    {{
        R5900Context ctx{{}};
        alignas(16) uint16_t left[8] = {{{', '.join(map(str, input_a))}}};
        alignas(16) uint16_t right[8] = {{{', '.join(map(str, input_b))}}};
        {' '.join(setup)}
        binding_{number}(&ctx);
        alignas(16) uint16_t actual[8];
        std::memcpy(actual, &ctx.r[{rd}], sizeof(actual));
        check(std::array{{actual[0], actual[1], actual[2], actual[3],
                         actual[4], actual[5], actual[6], actual[7]}} ==
              std::array<uint16_t, 8>{{{', '.join(f'0x{x:04x}u' for x in out)}}},
              "PINTEH actual translated interleave");
    }}
""")

    source = f"""#include "ps2_runtime_macros.h"
#include "mmi_isa.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif
static void check(bool ok, const char* message) {{
    if (!ok) throw std::runtime_error(message);
}}
{''.join(functions)}
int main() {{
#ifdef _WIN32
    SetErrorMode(0x8003);
#endif
    try {{
        {''.join(checks)}
        std::cout << "Freshly prepared local MMI bindings passed\\n";
        return 0;
    }} catch (const std::exception& e) {{
        std::cerr << e.what() << '\\n';
        return 1;
    }}
}}
"""
    includes = include_dirs(private_header_dir)
    with tempfile.TemporaryDirectory(prefix="ee-mmi-", dir=ROOT / "build") as directory:
        path = Path(directory) / "mmi.cpp"
        exe = Path(directory) / ("mmi.exe" if os.name == "nt" else "mmi")
        path.write_text(source, encoding="utf-8")
        command = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG", "-msse4.1",
                   *force_include_options(private_header_dir or ROOT / "build/native/private_headers"),
                   *[f"-I{item}" for item in includes], str(path), "-o", str(exe)]
        _run_quietly(command, "binding compilation", 120)
        _run_quietly([str(exe)], "binding execution", 20)


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3):
        print("Usage: run_ee_mmi_isa_test.py <configured lift> [private header directory]",
              file=sys.stderr)
        sys.exit(2)
    try:
        run(Path(sys.argv[1]), Path(sys.argv[2]) if len(sys.argv) == 3 else None)
    except RuntimeError as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
    except Exception:
        print("Local MMI binding validation failed", file=sys.stderr)
        sys.exit(1)
