"""Compile and run the actual prepared private movement clamp, without launching the game."""
import ctypes
import os
from pathlib import Path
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
    prepared = vu.prepare_source(original, vu.CLAMP_UNIT)
    start = prepared.index("    ctx->pc = 0x1b8244u;")
    sequence = prepared[start:prepared.rindex("}")]
    if sequence.count("drakengard::eeVu0MinMaxXyz(") != 2 or sequence.count(vu.DISCARD + "(") != 2:
        raise ValueError("Unexpected prepared clamp sequence")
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
