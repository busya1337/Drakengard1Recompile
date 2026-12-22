"""Windows x64 native PAL RU build. Run from a short source checkout."""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

from intake import ROOT
from lift import TOOL_COMMIT


def run(*cmd):
    print(">", *cmd, flush=True)
    subprocess.run([str(x) for x in cmd], check=True, cwd=ROOT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ["iso", "bios", "mec"]:
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument(
        "--deps", type=Path, help="Optional local CMake FetchContent sources"
    )
    args = parser.parse_args()
    iso, bios, mec = [p.resolve() for p in (args.iso, args.bios, args.mec)]
    os.chdir(ROOT)
    source = ROOT / "tools/ps2recomp"
    version = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if version != TOOL_COMMIT or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain"]
    ):
        parser.error("Expected clean PS2Recomp checkout at " + TOOL_COMMIT)
    if not all(shutil.which(x) for x in ["clang++", "clang", "ninja", "cmake"]):
        parser.error("Add llvm-mingw, Ninja and CMake to PATH")
    run(sys.executable, "scripts/prepare_pal.py", iso, bios, mec)
    common = [
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=clang",
        "-DCMAKE_CXX_COMPILER=clang++",
        "-DPS2X_BUILD_TEST=OFF",
        "-DPS2X_BUILD_STUDIO=OFF",
        "-DPS2X_BUILD_ANALYZER=OFF",
    ]
    if args.deps:
        common.extend(
            f"-DFETCHCONTENT_SOURCE_DIR_{p.name.upper()}={p.resolve().as_posix()}"
            for p in args.deps.iterdir()
            if p.is_dir()
        )
    run(
        "cmake",
        "-S",
        source,
        "-B",
        "build/ps2recomp-tools",
        *common,
        "-DPS2X_BUILD_RUNTIME=OFF",
    )
    run(
        "cmake",
        "--build",
        "build/ps2recomp-tools",
        "--target",
        "ps2_recomp",
        "-j",
        args.jobs,
    )
    run(sys.executable, "scripts/translate_pal.py")
    run(
        "cmake",
        "-S",
        source,
        "-B",
        "build/native",
        *common,
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_ENABLE_DEBUG_UI=OFF",
        "-DPS2X_ENABLE_AGRESSIVE_LOGS=OFF",
        "-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG -mavx2 -fno-fast-math",
        "-DCMAKE_EXE_LINKER_FLAGS=-Wl,--stack,8388608",
        "-DPython3_EXECUTABLE=" + sys.executable,
        "-DCMAKE_PROJECT_PS2RetroX_INCLUDE="
        + (ROOT / "native/runner/overlay.cmake").as_posix(),
    )
    run(
        "cmake",
        "--build",
        "build/native",
        "--target",
        "ps2EntryRunner",
        "-j",
        args.jobs,
    )
    run(
        sys.executable,
        "scripts/package_pal.py",
        iso,
        "--clang-bin",
        Path(shutil.which("clang++")).parent,
    )


if __name__ == "__main__":
    main()
