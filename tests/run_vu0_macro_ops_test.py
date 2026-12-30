"""Compile helper semantic vectors and prepared real-unit syntax checks."""
import ctypes
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import ee_sqrt
import mmi_isa_prepare
import prepare_vu0_registers as vu


PREPARED_UNITS = (
    "fn_00120898_0x120898.cpp",   # vrsqrt + lqc2/sqc2
    "fn_00120900_0x120900.cpp",   # vsqrt
    "fn_0022BFE4_0x22bfe4.cpp",   # vclipw + ftoi
    "fn_00121500_0x121500.cpp",   # vrnext
    "fn_002FC970_0x2fc970.cpp",   # vlqi
    "fn_002FC934_0x2fc934.cpp",   # vsqi
    "fn_001CBB94_0x1cbb94.cpp",   # vftoi
    "fn_00264820_0x264820.cpp",   # vabs
    "fn_001214E8_0x1214e8.cpp",   # ctc2 R
    "fn_00120008_0x120008.cpp",   # movn
    "fn_002797F4_0x2797f4.cpp",   # addi
    "fn_0015FD30_0x15fd30.cpp",   # daddiu
    "fn_002A7634_0x2a7634.cpp",   # dadd
    "fn_0029484C_0x29484c.cpp",   # MMI extra + FPU
)


def _run(command, label):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"{label} failed:\n{result.stdout}\n{result.stderr}")


def compile_fixture():
    source = ROOT / "native/bootstrap_smoke/vu0_macro_ops_tests.cpp"
    with tempfile.TemporaryDirectory(prefix="vu0-macro-ops-") as directory:
        exe = Path(directory) / ("vu0_macro_ops.exe" if os.name == "nt" else "vu0_macro_ops")
        _run([
            os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
            "-msse4.1", f"-I{ROOT / 'native/runner'}", str(source), "-o", str(exe),
        ], "macro-VU/EE semantic helper fixture build")
        _run([str(exe)], "macro-VU/EE semantic helper fixture run")


def syntax_check_prepared_units():
    private_headers = ROOT / "build/native/private_headers"
    if not (private_headers / "runtime/ps2_vu1.h").is_file():
        return
    includes = [
        ROOT / "native/runner",
        private_headers,
        ROOT / "tools/ps2recomp/ps2xRuntime/include",
        ROOT / "tools/ps2recomp/ps2xRuntime/src/lib",
        ROOT / "tools/ps2recomp/ps2xIOP/include",
    ]
    with tempfile.TemporaryDirectory(prefix="vu0-prepared-syntax-") as directory:
        root = Path(directory)
        stubs = root / "stubs"
        stubs.mkdir()
        prepared_units = {}
        called_functions = set()
        for name in PREPARED_UNITS:
            original = (ROOT / "generated/lift-011" / name).read_text(encoding="utf-8")
            bindings = vu.audit_source_batch(((name, original),), strict=False)
            prepared = vu.prepare_source(
                ee_sqrt.correct_sqrt_sources(original), name, bindings.get(name))
            prepared = mmi_isa_prepare.prepare_text(prepared, name)
            prepared_units[name] = prepared
            called_functions.update(re.findall(
                r"\b(fn_[0-9A-Fa-f]+_0x[0-9A-Fa-f]+)\b", prepared))
        declarations = "#pragma once\n" + "".join(
            f"void {name}(uint8_t*, R5900Context*, PS2Runtime*);\n"
            for name in sorted(called_functions))
        for header in ("ps2_recompiled_functions.h", "ps2_recompiled_stubs.h",
                       "ps2_syscalls.h", "ps2_stubs.h"):
            (stubs / header).write_text(
                declarations if header == "ps2_recompiled_functions.h" else "#pragma once\n",
                encoding="utf-8")
        for name, prepared in prepared_units.items():
            path = root / name
            path.write_text(prepared, encoding="utf-8")
            _run([
                os.environ.get("CXX", "clang++"), "-std=c++20", "-msse4.1",
                "-fsyntax-only", f"-I{stubs}",
                *[f"-I{path_}" for path_ in includes], str(path),
            ], f"prepared syntax check {name}")


def main():
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)
    compile_fixture()
    syntax_check_prepared_units()
    print("Prepared macro-VU/EE semantics checks passed")


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
