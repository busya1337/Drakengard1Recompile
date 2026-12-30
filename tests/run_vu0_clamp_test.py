"""Compile and run the actual prepared private movement clamp, without launching the game."""
import ctypes
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import prepare_vu0_registers as vu


def main():
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)
    original = (ROOT / "generated/lift-011" / vu.CLAMP_UNIT).read_text(encoding="utf-8")
    result_flags = vu.audit_source_batch(
        [(vu.CLAMP_UNIT, original)], strict=False)[vu.CLAMP_UNIT]
    prepared = vu.prepare_source(original, vu.CLAMP_UNIT, result_flags)
    start = prepared.index("    ctx->pc = 0x1b8244u;")
    sequence = prepared[start:prepared.rindex("}")]
    if sequence.count("drakengard::eeVu0MinMaxXyz(") != 2 or sequence.count(vu.DISCARD + "(") != 2:
        raise ValueError("Unexpected prepared clamp sequence")
    for pc in (0x1b8260, 0x1b8278):
        instruction = sequence.index(f"    ctx->pc = 0x{pc:x}u;")
        next_instruction = sequence.find("    ctx->pc = ", instruction + 1)
        body = sequence[instruction:next_instruction if next_instruction != -1 else len(sequence)]
        result = body.find("__m128 res =")
        flags = re.search(r"drakengard::eeVu0ResultFlags\s*\(\s*ctx\s*,\s*\w+u?\s*,\s*res\s*\)", body)
        if (result == -1 or not flags or flags.start() < result
                or body.count(vu.DISCARD + "(") != 1):
            raise ValueError(f"Missing flag projection after clamp result at {pc:#x}")
    if len(re.findall(r"drakengard::eeVu0ResultFlags\s*\(", sequence)) != 2:
        raise ValueError("Expected exactly two clamp MAC flag updates")
    first_read_pc = sequence.index("    ctx->pc = 0x1b8274u;")
    first_read_end = sequence.index("    ctx->pc = ", first_read_pc + 1)
    first_read = sequence[first_read_pc:first_read_end]
    cfc_read = "    SET_GPR_U32(ctx, 12, ctx->vu0_mac_flags);"
    if first_read.count(cfc_read) != 1:
        raise ValueError("Missing clamp MAC CFC2 read at 0x1b8274")
    sequence = sequence.replace(
        cfc_read, cfc_read + "\n    observed_first_mac_read = GPR_U32(ctx, 12);", 1)
    template = (ROOT / "native/bootstrap_smoke/vu0_clamp_tests.cpp").read_text(encoding="utf-8")
    marker = "    // PREPARED_CLAMP_SEQUENCE"
    if template.count(marker) != 1:
        raise ValueError("Missing or repeated test insertion marker")
    includes = [ROOT / "native/runner", ROOT / "build/native/private_headers",
                ROOT / "tools/ps2recomp/ps2xRuntime/include",
                ROOT / "tools/ps2recomp/ps2xRuntime/src/lib",
                ROOT / "tools/ps2recomp/ps2xIOP/include"]
    with tempfile.TemporaryDirectory(prefix="vu0-clamp-", dir=ROOT / "build") as directory:
        source = Path(directory) / "clamp.cpp"
        exe = Path(directory) / ("clamp.exe" if os.name == "nt" else "clamp")
        source.write_text(template.replace(marker, sequence), encoding="utf-8")
        command = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG", "-msse4.1",
                   *[f"-I{path}" for path in includes], str(source), "-o", str(exe)]
        subprocess.run(command, check=True, timeout=120)
        subprocess.run([str(exe)], check=True, timeout=20)


if __name__ == "__main__":
    main()
