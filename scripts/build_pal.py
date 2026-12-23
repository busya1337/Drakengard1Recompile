"""Native PAL RU build for Windows x64 or Linux x64 from a short checkout."""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

from build_paths import build_root, recompiler_executable, target_is_windows
from intake import ROOT
from offline_deps import patch_offline_ffmpeg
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
    parser.add_argument("--packaged", action="store_true", help="Use the packaged toolchain")
    parser.add_argument("--offline", action="store_true", help="Disable CMake network fetching")
    parser.add_argument("--recompiler", type=Path, help="Packaged recompiler executable")
    parser.add_argument("--skip-prepare", action="store_true")
    parser.add_argument("--skip-translate", action="store_true")
    parser.add_argument("--skip-package", action="store_true")
    args = parser.parse_args()
    if args.offline and not args.deps:
        parser.error("--offline requires --deps DIR")
    if args.deps and not args.deps.is_dir():
        parser.error("--deps must be an existing directory")
    if args.offline and not args.packaged:
        parser.error("--offline requires --packaged; PS2Recomp tool dependencies are not vendored")
    if args.recompiler and not args.packaged:
        parser.error("--recompiler requires --packaged")
    source = ROOT / "tools/ps2recomp"
    if args.packaged:
        if not args.recompiler:
            parser.error("--packaged requires --recompiler PATH")
        if not source.is_dir():
            parser.error("Missing tools/ps2recomp directory")
        if os.environ.get("DRAKENGARD_PS2RECOMP_COMMIT") != TOOL_COMMIT:
            parser.error("DRAKENGARD_PS2RECOMP_COMMIT must equal " + TOOL_COMMIT)
        if args.recompiler.is_symlink() or not args.recompiler.is_file():
            parser.error("--recompiler must be a regular file")
        packaged_recompiler = recompiler_executable(ROOT)
        packaged_recompiler.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(args.recompiler, packaged_recompiler)
    iso, bios, mec = [p.resolve() for p in (args.iso, args.bios, args.mec)]
    if not all(path.is_file() for path in (iso, bios, mec)):
        parser.error("ISO, BIOS, and MEC inputs must be regular files")
    os.chdir(ROOT)
    if not args.packaged:
        version = subprocess.check_output(
            ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
        ).strip()
        if version != TOOL_COMMIT or subprocess.check_output(
            ["git", "-C", str(source), "status", "--porcelain"]
        ):
            parser.error("Expected clean PS2Recomp checkout at " + TOOL_COMMIT)
    windows = target_is_windows()
    if windows:
        if not all(shutil.which(x) for x in ["clang++", "clang", "ninja", "cmake"]):
            parser.error("Add llvm-mingw, Ninja and CMake to PATH")
        cc, cxx = "clang", "clang++"
    else:
        if not all(shutil.which(x) for x in ["ninja", "cmake"]):
            parser.error("Add Ninja and CMake to PATH")
        cc, cxx = ("clang", "clang++") if shutil.which("clang++") else ("gcc", "g++")
        if not (shutil.which(cc) and shutil.which(cxx)):
            parser.error("Add a C/C++ compiler (clang or gcc) to PATH")
    tools = build_root(ROOT, windows) / "ps2recomp-tools"
    native = build_root(ROOT, windows) / "native"
    if not args.skip_prepare:
        run(sys.executable, "scripts/prepare_pal.py", iso, bios, mec)
    common = [
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=" + cc,
        "-DCMAKE_CXX_COMPILER=" + cxx,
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
    if args.offline:
        common.append("-DFETCHCONTENT_FULLY_DISCONNECTED=ON")
        raylib = args.deps / "raylib"
        if not raylib.is_dir():
            parser.error("--offline requires deps/raylib")
        if windows:
            ffmpeg = args.deps / "ffmpeg"
            if not ffmpeg.is_dir():
                parser.error("--offline Windows builds require deps/ffmpeg")
            patch_offline_ffmpeg(source)
    if not args.packaged:
        run(
            "cmake",
            "-S",
            source,
            "-B",
            tools,
            *common,
            "-DPS2X_BUILD_RUNTIME=OFF",
        )
        run(
            "cmake",
            "--build",
            tools,
            "--target",
            "ps2_recomp",
            "-j",
            args.jobs,
        )
    if not args.skip_translate:
        run(sys.executable, "scripts/translate_pal.py")
    native_args = [
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_ENABLE_DEBUG_UI=OFF",
        "-DPS2X_ENABLE_AGRESSIVE_LOGS=OFF",
        "-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG -mavx2 -fno-fast-math",
        "-DPython3_EXECUTABLE=" + sys.executable,
        "-DCMAKE_PROJECT_PS2RetroX_INCLUDE="
        + (ROOT / "native/runner/overlay.cmake").as_posix(),
    ]
    if windows:
        native_args.append("-DCMAKE_EXE_LINKER_FLAGS=-Wl,--stack,8388608")
    if args.offline and windows:
        native_args.append("-DPS2X_OFFLINE_FFMPEG_DIR=" + (args.deps / "ffmpeg").resolve().as_posix())
    run("cmake", "-S", source, "-B", native, *common, *native_args)
    run(
        "cmake",
        "--build",
        native,
        "--target",
        "ps2EntryRunner",
        "-j",
        args.jobs,
    )
    if not args.skip_package:
        package = [sys.executable, "scripts/package_pal.py", iso]
        if windows:
            package.extend(["--clang-bin", Path(shutil.which("clang++")).parent])
        run(*package)


if __name__ == "__main__":
    main()
