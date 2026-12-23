"""Build a verified, self-contained Windows release kit."""
import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import sys
import urllib.request
import zipfile

import make_build_kit

ASSETS = {
    "llvm": {
        "filename": "llvm-mingw-20261215-ucrt-x86_64.zip",
        "url": "https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip",
        "sha256": "3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797",
    },
    "cmake": {
        "filename": "cmake-4.5.2-windows-x86_64.zip",
        "url": "https://github.com/Kitware/CMake/releases/download/v4.5.2/cmake-4.5.2-windows-x86_64.zip",
        "sha256": "146cb18047db605762c0ac1297fc52236d6d03ac0b866a40bbd680534d96d01d",
    },
    "ninja": {
        "filename": "ninja-win.zip",
        "url": "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip",
        "sha256": "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65",
    },
    "ninja_license": {
        "filename": "ninja-COPYING.txt",
        "url": "https://raw.githubusercontent.com/ninja-build/ninja/v1.13.2/COPYING",
        "sha256": "eb7e9ab9690124c5c9f42bdc81383d886a3dede26345b6ed15bbad7caf81f7ea",
    },
    "python": {
        "filename": "python-3.12.10-embed-amd64.zip",
        "url": "https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip",
        "sha256": "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3",
    },
    "ffmpeg": {
        "filename": "ffmpeg-n7.1-241205-lgpl-amd64-shared.zip",
        "url": "https://github.com/System233/ffmpeg-msvc-prebuilt/releases/download/n7.1-241205/ffmpeg-n7.1-241205-lgpl-amd64-shared.zip",
        "sha256": "b985887dbca8c0a9a4c47f9d2bac7ec3ab994335b1b7fe7000bdb1dcd772ac68",
    },
    "lgpl": {
        "filename": "lgpl-3.0.txt",
        "url": "https://www.gnu.org/licenses/lgpl-3.0.txt",
        "sha256": "e3a994d82e644b03a792a930f574002658412f62407f5fee083f2555c5f23118",
    },
}


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def verify_file_hash(path: Path, expected: str) -> None:
    actual = file_sha256(path)
    if actual != expected:
        raise ValueError(f"SHA-256 mismatch for {path}: expected {expected}, got {actual}")


def ensure_asset(name: str, cache: Path, assets=ASSETS) -> Path:
    asset = assets[name]
    cache = Path(cache)
    cache.mkdir(parents=True, exist_ok=True)
    destination = cache / asset["filename"]
    if destination.exists():
        verify_file_hash(destination, asset["sha256"])
        return destination
    part = destination.with_name(destination.name + ".part")
    try:
        curl = shutil.which("curl")
        if curl:
            result = subprocess.run(
                [curl, "-fL", "--retry", "5", "--retry-delay", "2",
                 "--connect-timeout", "30", "--max-time", "900",
                 "-o", str(part), asset["url"]],
                capture_output=True, text=True, check=False,
            )
            if result.returncode:
                raise ValueError(
                    f"curl download failed (exit {result.returncode}): "
                    f"{result.stderr.strip()}"
                )
        else:
            with urllib.request.urlopen(asset["url"], timeout=120) as response, part.open("wb") as stream:
                shutil.copyfileobj(response, stream)
                stream.flush()
                os.fsync(stream.fileno())
        verify_file_hash(part, asset["sha256"])
        os.replace(part, destination)
    except Exception:
        part.unlink(missing_ok=True)
        raise
    return destination


def safe_extract_zip(archive: Path, dest: Path) -> None:
    dest = Path(dest)
    dest.mkdir(parents=True, exist_ok=True)
    root = dest.resolve()
    with zipfile.ZipFile(archive) as source:
        validated = []
        for item in source.infolist():
            name = item.filename
            mode = item.external_attr >> 16
            kind = stat.S_IFMT(mode)
            if (not name or "\\" in name or ":" in name or name.startswith("/")
                    or any(part in ("", ".", "..") for part in PurePosixPath(name.rstrip("/")).parts)
                    or stat.S_ISLNK(mode)
                    or (kind not in (0, stat.S_IFDIR, stat.S_IFREG))):
                raise ValueError(f"Unsafe zip entry: {name!r}")
            relative = PurePosixPath(name.rstrip("/"))
            if not relative.parts:
                raise ValueError(f"Unsafe zip entry: {name!r}")
            target = dest.joinpath(*relative.parts)
            if not target.resolve(strict=False).is_relative_to(root):
                raise ValueError(f"Unsafe zip entry: {name!r}")
            is_dir = item.is_dir() or stat.S_ISDIR(mode)
            if item.is_dir() and kind == stat.S_IFREG:
                raise ValueError(f"Invalid zip entry type: {name!r}")
            validated.append((item, target, is_dir))
        for item, target, is_dir in validated:
            if is_dir:
                target.mkdir(parents=True, exist_ok=True)
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                with source.open(item) as src, target.open("wb") as out:
                    shutil.copyfileobj(src, out)


def release_version(value=None, environ=os.environ) -> str:
    if value is None:
        value = environ.get("GITHUB_REF_NAME", "local")
        if environ.get("GITHUB_SHA"):
            value += "-" + environ["GITHUB_SHA"][:7]
    value = re.sub(r"[^A-Za-z0-9._-]", "-", value)
    if not value:
        raise ValueError("Version must not be empty")
    return value


def setup_script() -> bytes:
    return ("\r\n".join((
        "@echo off", "setlocal", 'set "PYTHONDONTWRITEBYTECODE=1"',
        'set "PYTHONUTF8=1"',
        '"%~dp0toolchain\\python\\python.exe" "%~dp0source\\scripts\\local_setup.py" --kit "%~dp0." %*',
        "exit /b %ERRORLEVEL%", "",
    ))).encode("ascii")


def zip_kit(kit: Path, output: Path) -> Path:
    kit, output = Path(kit), Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for current, dirs, files in os.walk(kit, followlinks=False):
            dirs.sort()
            files.sort()
            current = Path(current)
            for name in dirs + files:
                path = current / name
                info = path.lstat()
                if not (stat.S_ISDIR(info.st_mode) or stat.S_ISREG(info.st_mode)):
                    raise ValueError(f"Unsupported kit entry: {path}")
                if stat.S_ISREG(info.st_mode):
                    archive.write(path, path.relative_to(kit).as_posix())
    return output


def write_checksum(path: Path) -> Path:
    path = Path(path)
    sums = path.parent / "SHA256SUMS"
    temporary = sums.with_name(sums.name + ".tmp")
    temporary.write_text(f"{file_sha256(path)}  {path.name}\n", encoding="ascii", newline="\n")
    os.replace(temporary, sums)
    return sums


def _copy(source: Path, destination: Path) -> None:
    if source.is_dir():
        shutil.copytree(source, destination, dirs_exist_ok=True)
    else:
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)


def _absolute_args(args):
    for name in ("out", "work", "cache", "source_root", "ps2recomp", "raylib", "launcher", "recompiler"):
        value = getattr(args, name, None)
        if value is not None:
            setattr(args, name, Path(os.path.abspath(value)))
    return args


def prepare_toolchains(work: Path, cache: Path) -> tuple[Path, Path]:
    toolchains = work / "toolchains"
    toolchains.mkdir(parents=True, exist_ok=True)
    archives = {name: ensure_asset(name, cache) for name in ASSETS}
    extracted = work / "extracted"
    extracted.mkdir(parents=True, exist_ok=True)
    for name in ("llvm", "cmake", "ninja", "python"):
        safe_extract_zip(archives[name], extracted / name)
    ffmpeg_root = work / "deps/ffmpeg"
    safe_extract_zip(archives["ffmpeg"], ffmpeg_root)

    llvm_root = extracted / "llvm/llvm-mingw-20261215-ucrt-x86_64"
    llvm = toolchains / "llvm-mingw"
    for name in ("bin", "include", "lib", "share", "x86_64-w64-mingw32", "LICENSE.TXT"):
        _copy(llvm_root / name, llvm / name)

    cmake_root = extracted / "cmake/cmake-4.5.2-windows-x86_64"
    cmake = toolchains / "cmake"
    for name in ("bin", "share"):
        _copy(cmake_root / name, cmake / name)
    _copy(cmake_root / "doc/cmake/LICENSE.rst", cmake / "LICENSE.rst")
    if not (cmake / "bin/cmake.exe").is_file():
        raise ValueError("CMake archive is missing bin/cmake.exe")

    ninja = toolchains / "ninja"
    _copy(extracted / "ninja/ninja.exe", ninja / "ninja.exe")
    _copy(archives["ninja_license"], ninja / "COPYING.txt")

    python = toolchains / "python"
    _copy(extracted / "python", python)
    (python / "python312._pth").unlink(missing_ok=True)
    if not (python / "python.exe").is_file():
        raise ValueError("Python archive is missing python.exe")

    if not (ffmpeg_root / "bin/avcodec.lib").is_file() or not (ffmpeg_root / "include").is_dir():
        raise ValueError("FFmpeg archive is missing bin/avcodec.lib or include/")
    (work / "licenses").mkdir(parents=True, exist_ok=True)
    shutil.copy2(archives["lgpl"], work / "licenses/LGPL-3.0.txt")
    return toolchains, ffmpeg_root


def build(args) -> tuple[Path, Path]:
    args = _absolute_args(args)
    if args.target != "windows-x64":
        raise ValueError(f"Unsupported target: {args.target}; only windows-x64 is supported")
    version = release_version(args.version)
    work = args.work
    work.mkdir(parents=True, exist_ok=True)
    kit = work / "kit"
    if kit.exists() and (not kit.is_dir() or any(kit.iterdir())):
        raise ValueError(f"Kit work directory must be fresh or empty: {kit}")
    toolchains, ffmpeg = prepare_toolchains(work, args.cache or work / "cache")
    make_build_kit.create_kit(kit, args.target, args.recompiler, args.raylib, args.launcher,
                              args.ps2recomp, ffmpeg, toolchains=[
                                  toolchains / "llvm-mingw", toolchains / "python",
                                  toolchains / "cmake", toolchains / "ninja",
                              ], version=version, source_root=args.source_root)
    (kit / "setup.cmd").write_bytes(setup_script())
    shutil.copy2(work / "licenses/LGPL-3.0.txt", kit / "Qt-LICENSE-LGPL-3.0.txt")
    notices = kit / "THIRD_PARTY_NOTICES.txt"
    with notices.open("a", encoding="utf-8", newline="\n") as stream:
        stream.write("\nRelease asset pins:\n")
        for asset in ASSETS.values():
            stream.write(f"  {asset['filename']} — {asset['url']} — SHA-256 {asset['sha256']}\n")
        stream.write(
            "\nPython: LICENSE.txt; CMake: LICENSE.rst; LLVM-MinGW: LICENSE.TXT; "
            "Ninja: COPYING.txt.\n"
            "PS2Recomp, raylib, and Drakengard source license files are included with their sources.\n"
            "FFmpeg prebuilt source: https://github.com/System233/ffmpeg-msvc-prebuilt/releases/tag/n7.1-241205; "
            "licenses/ are included under deps/ffmpeg.\n"
            "Qt 6.8.3 is dynamically linked in launcher/ under LGPLv3; see "
            "Qt-LICENSE-LGPL-3.0.txt and the Qt license notices.\n"
        )

    output = args.out / f"drakengard-kit-windows-x64-{version}.zip"
    zip_kit(kit, output)
    write_checksum(output)
    verify_root = work / "verify kit"
    if verify_root.exists():
        if any(verify_root.iterdir()):
            raise ValueError(f"Verification directory must be empty: {verify_root}")
    else:
        verify_root.mkdir(parents=True)
    safe_extract_zip(output, verify_root)
    make_build_kit.verify_kit(verify_root)
    for required in ("setup.cmd", "THIRD_PARTY_NOTICES.txt", "Qt-LICENSE-LGPL-3.0.txt"):
        if not (verify_root / required).is_file():
            raise ValueError(f"Release kit is missing {required}")
    if any(p.name == "__pycache__" or p.suffix == ".pyc" for p in verify_root.rglob("*")):
        raise ValueError("Release kit contains Python bytecode")
    if os.name == "nt":
        env = os.environ.copy()
        env.update(PATH=r"C:\Windows\System32;C:\Windows", PYTHONDONTWRITEBYTECODE="1", PYTHONUTF8="1")
        if "SystemRoot" in os.environ:
            env["SystemRoot"] = os.environ["SystemRoot"]
        commands = (
            [str(verify_root / "toolchain/python/python.exe"),
             str(verify_root / "source/scripts/local_setup.py"), "--help"],
            ["cmd.exe", "/c", str(verify_root / "setup.cmd"), "--help"],
        )
        for command in commands:
            result = subprocess.run(command, cwd=verify_root, env=env, capture_output=True, text=True)
            if result.returncode:
                raise ValueError(f"Windows smoke command failed ({result.returncode}): {result.stderr}")
        make_build_kit.verify_kit(verify_root)
    return output, output.parent / "SHA256SUMS"


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "work", "source-root", "ps2recomp", "raylib", "launcher", "recompiler"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--cache", type=Path)
    parser.add_argument("--target", default="windows-x64")
    parser.add_argument("--version")
    args = parser.parse_args(argv)
    try:
        args = _absolute_args(args)
        archive, sums = build(args)
        print(f"Release kit: {archive} ({archive.stat().st_size} bytes)")
        print(f"Checksums: {sums}")
        if os.name != "nt":
            print("Windows execution smoke tests skipped on this host.")
        return 0
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        print(f"Release kit failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
