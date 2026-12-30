"""Locate built native executables for the host or Windows cross-build."""
import os
from pathlib import Path
import shutil


def target_is_windows():
    if os.name == "nt":
        return True
    toolchain = Path(os.environ.get("CMAKE_TOOLCHAIN_FILE", "")).name.lower()
    return any(token in toolchain for token in ("windows", "mingw", "win32", "win64"))


def _find(candidates, fallback):
    for path in candidates:
        if path.is_file():
            return path
    return fallback


def relative_to_root(path, root):
    """Return a POSIX path relative to root, or an absolute path when outside it."""
    path, root = Path(path).resolve(), Path(root).resolve()
    return path.relative_to(root).as_posix() if path.is_relative_to(root) else path.as_posix()


def build_root(root, windows=None):
    if windows is None:
        windows = target_is_windows()
    return root / "build" if windows else root / "build/linux"


def recompiler_executable(root, windows=None):
    if windows is None:
        windows = target_is_windows()
    base = build_root(root, windows) / "ps2recomp-tools/ps2xRecomp"
    names = ["ps2_recomp.exe", "ps2_recomp"] if windows else ["ps2_recomp", "ps2_recomp.exe"]
    candidates = [base / names[0], base / "Release" / names[0],
                  base / names[1], base / "Release" / names[1]]
    return _find(candidates, candidates[0])


def runner_executable(root, windows=None):
    if windows is None:
        windows = target_is_windows()
    base = build_root(root, windows) / "native/ps2xRuntime"
    names = ["ps2EntryRunner.exe", "ps2EntryRunner"] if windows else ["ps2EntryRunner", "ps2EntryRunner.exe"]
    candidates = [base / names[0], base / "Release" / names[0],
                  base / names[1], base / "Release" / names[1]]
    return _find(candidates, candidates[0])


def executable_command(path):
    """Run a Windows cross-build executable through Wine on a Linux host."""
    if os.name != "nt" and path.suffix.lower() == ".exe":
        wine = shutil.which("wine")
        if wine:
            return [wine, str(path)]
    return [str(path)]
