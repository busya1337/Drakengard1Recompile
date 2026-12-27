"""Compile and run the actual prepared private activation sequence; no game launch."""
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
    original = (ROOT / "generated/lift-011" / vu.ACTIVATION_UNIT).read_text(encoding="utf-8")
    prepared = vu.prepare_source(original, vu.ACTIVATION_UNIT)
    start = prepared.index("    // 0x130838:")
    end = prepared.index("    ctx->pc = 0x130874u;\nlabel_130874:")
    sequence = prepared[start:end]
    if sequence.count("drakengard::eeVu0ActivationMinMax(") != 2:
        raise ValueError("Unexpected prepared activation sequence")
    template = (ROOT / "native/bootstrap_smoke/vu0_activation_tests.cpp").read_text(encoding="utf-8")
    marker = "    // PREPARED_ACTIVATION_SEQUENCE"
    if template.count(marker) != 1:
        raise ValueError("Missing or repeated test insertion marker")
    includes = [ROOT / "native/runner", ROOT / "build/native/private_headers",
                ROOT / "tools/ps2recomp/ps2xRuntime/include",
                ROOT / "tools/ps2recomp/ps2xRuntime/src/lib",
                ROOT / "tools/ps2recomp/ps2xIOP/include"]
    with tempfile.TemporaryDirectory(prefix="vu0-activation-", dir=ROOT / "build") as directory:
        source = Path(directory) / "activation.cpp"
        exe = Path(directory) / ("activation.exe" if os.name == "nt" else "activation")
        source.write_text(template.replace(marker, sequence), encoding="utf-8")
        command = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG", "-msse4.1",
                   *[f"-I{path}" for path in includes], str(source), "-o", str(exe)]
        subprocess.run(command, check=True, timeout=120)
        subprocess.run([str(exe)], check=True, timeout=20)


if __name__ == "__main__":
    main()
