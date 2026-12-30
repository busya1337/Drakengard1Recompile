"""Compile and run the two prepared actor-position clamps, without launching the game."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import prepare_vu0_registers as vu


ACTORS = (
    ("fn_00136094_0x136094.cpp", 0x13609c, 0x1360b4, 0x1360ac),
    ("fn_00137CF8_0x137cf8.cpp", 0x137d00, 0x137d18, 0x137d10),
)


def block(source, first_pc, last_pc):
    start = source.index(f"    ctx->pc = 0x{first_pc:x}u;")
    end = source.index(f"    ctx->pc = 0x{last_pc + 4:x}u;", start)
    sequence = source[start:end]
    pcs = [int(line.split("0x", 1)[1].split("u", 1)[0], 16)
           for line in sequence.splitlines() if line.startswith("    ctx->pc = ")]
    if pcs != list(range(first_pc, last_pc + 4, 4)):
        raise ValueError(f"Unexpected actor clamp instruction window at {first_pc:#x}")
    return sequence


def main():
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)
    actor_clamps = getattr(vu, "ACTOR_CLAMPS", None)
    if actor_clamps != {filename: first_min_pc
                        for filename, _, _, first_min_pc in ACTORS}:
        raise ValueError("Unexpected or missing prepared actor clamp bindings")

    prepared_blocks = []
    for filename, first_pc, last_pc, _ in ACTORS:
        original = (ROOT / "generated/lift-011" / filename).read_text(encoding="utf-8")
        prepared = vu.prepare_source(original, filename)
        sequence = block(prepared, first_pc, last_pc)
        if sequence.count("drakengard::eeVu0MinMaxXyz(") != 2:
            raise ValueError(f"Expected two prepared XYZ min/max helpers in {filename}")
        prepared_blocks.append(sequence)

    template = (ROOT / "native/bootstrap_smoke/vu0_actor_clamp_tests.cpp").read_text(
        encoding="utf-8")
    marker = "    // PREPARED_ACTOR_CLAMP_SEQUENCES"
    if template.count(marker) != 1:
        raise ValueError("Missing or repeated actor test insertion marker")
    functions = "\n".join(
        f"static void clamp_actor_{i}(uint8_t* rdram, R5900Context* ctx) {{\n"
        f"{sequence}\n}}"
        for i, sequence in enumerate(prepared_blocks))
    includes = [ROOT / "native/runner",
                ROOT / "build/integration/production-runner/private_headers",
                ROOT / "build/native/private_headers",
                ROOT / "tools/ps2recomp/ps2xRuntime/include",
                ROOT / "tools/ps2recomp/ps2xRuntime/src/lib",
                ROOT / "tools/ps2recomp/ps2xIOP/include"]
    includes = [path for path in includes if path.is_dir()]
    with tempfile.TemporaryDirectory(prefix="vu0-actor-clamp-", dir=ROOT / "build") as directory:
        source = Path(directory) / "actor_clamp.cpp"
        exe = Path(directory) / ("actor_clamp.exe" if os.name == "nt" else "actor_clamp")
        source.write_text(template.replace(marker, functions), encoding="utf-8")
        command = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                   "-msse4.1", *[f"-I{path}" for path in includes], str(source), "-o", str(exe)]
        subprocess.run(command, check=True, timeout=120)
        subprocess.run([str(exe)], check=True, timeout=20)


if __name__ == "__main__":
    main()
