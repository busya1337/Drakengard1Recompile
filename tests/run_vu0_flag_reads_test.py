"""Compile real prepared VU0 flag producer/reader blocks against fake state."""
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

INSTRUCTION = re.compile(r"(?m)^[ \t]*// 0x([0-9a-fA-F]+):")
LOCAL = re.compile(
    r"^[ \t]*(?:(?:const|volatile|static)\s+)*(?:u?int(?:8|16|32|64)_t|"
    r"unsigned(?:\s+int)?|__m128i?|float|double|bool|auto)\s+"
    r"\w+(?:\s*\[[^\]]+\])?(?:\s*=\s*[^;]+)?;[ \t]*$"
)


def instruction_block(source, pc):
    matches = list(INSTRUCTION.finditer(source))
    starts = [match for match in matches if int(match.group(1), 16) == pc]
    if len(starts) != 1:
        raise ValueError(f"Expected one prepared instruction at {pc:#x}")
    start = starts[0].start()
    following = next((match.start() for match in matches if match.start() > start), len(source))
    block = source[start:following].rstrip()
    if "ctx->pc =" not in block:
        raise ValueError(f"Missing prepared PC update at {pc:#x}")
    return block


def function_locals(source):
    function = vu.FUNCTION.search(source)
    if not function:
        raise ValueError("Missing generated function")
    first_instruction = INSTRUCTION.search(source, function.end())
    if not first_instruction:
        raise ValueError("Generated function has no instructions")
    return [line for line in source[function.end():first_instruction.start()].splitlines()
            if LOCAL.fullmatch(line)]


def require_flag_update(source, pc):
    block = instruction_block(source, pc)
    if "drakengard::eeVu0ResultFlags(" not in block:
        raise ValueError(f"Prepared MAC/S/Z update missing at {pc:#x}")
    return block


def main():
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002 | 0x8000)

    originals = {
        path.name: vu.correct_sqrt_sources(path.read_text(encoding="utf-8"))
        for path in sorted((ROOT / "generated/lift-011").glob("*.cpp"))
    }
    bindings = vu.audit_source_batch(originals.items())
    units = {
        name: vu.prepare_source(originals[name], name, bindings.get(name))
        for name in (
            "fn_0022BFE4_0x22bfe4.cpp",
            "fn_002ADE9C_0x2ade9c.cpp",
            "fn_002AB5B0_0x2ab5b0.cpp",
        )
    }

    def sequence(name, producers, readers):
        source = units[name]
        blocks = [require_flag_update(source, pc) for pc in producers]
        blocks.extend(instruction_block(source, pc) for pc in readers)
        return "\n".join([*function_locals(source), *blocks])

    replacements = {
        "// PREPARED_VMADDW_FLAG_READS": sequence(
            "fn_0022BFE4_0x22bfe4.cpp", [0x22bff8], [0x22c00c, 0x22c010]),
        "// PREPARED_STICKY_SUB_FLAG_READS": sequence(
            "fn_0022BFE4_0x22bfe4.cpp", [0x22c044, 0x22c048], [0x22c064, 0x22c068]),
        "// PREPARED_OVERLAPPING_PAIR_FLAG_READS": sequence(
            "fn_002ADE9C_0x2ade9c.cpp", [0x2adf08, 0x2adf0c], [0x2adf1c, 0x2adf20]),
        "// PREPARED_OVERLAPPING_TRIPLE_FLAG_READS": sequence(
            "fn_002AB5B0_0x2ab5b0.cpp", [0x2abbbc, 0x2abbc0, 0x2abbc4],
            [0x2abbd0, 0x2abbd4, 0x2abbd8]),
        "// PREPARED_VMUL_FLAG_READS": sequence(
            "fn_002AB5B0_0x2ab5b0.cpp", [0x2ab744], [0x2ab758, 0x2ab75c]),
    }

    template = (ROOT / "native/bootstrap_smoke/vu0_flag_reads_tests.cpp").read_text(
        encoding="utf-8"
    )
    for marker, sequence_text in replacements.items():
        if template.count(marker) != 1:
            raise ValueError(f"Missing or repeated test insertion marker: {marker}")
        template = template.replace(marker, sequence_text)

    includes = [
        ROOT / "native/runner",
        ROOT / "build/integration/production-runner/private_headers",
        ROOT / "build/native/private_headers",
        ROOT / "tools/ps2recomp/ps2xRuntime/include",
        ROOT / "tools/ps2recomp/ps2xRuntime/src/lib",
        ROOT / "tools/ps2recomp/ps2xIOP/include",
    ]
    includes = [path for path in includes if path.is_dir()]
    with tempfile.TemporaryDirectory(prefix="vu0-flag-reads-", dir=ROOT / "build") as directory:
        source = Path(directory) / "flag_reads.cpp"
        exe = Path(directory) / ("flag_reads.exe" if os.name == "nt" else "flag_reads")
        source.write_text(template, encoding="utf-8")
        command = [
            os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG", "-msse4.1",
            *[f"-I{path}" for path in includes], str(source), "-o", str(exe),
        ]
        subprocess.run(command, check=True, timeout=120)
        subprocess.run([str(exe)], check=True, timeout=20)


if __name__ == "__main__":
    main()
