"""Package a private native build. Never publish this output directory."""
from local_fingerprints import expected
from build_paths import runner_executable

import argparse
import os
import shutil
import stat
import tempfile
from pathlib import Path

from intake import ROOT, fingerprint
from config_ini import Ini, migrate_legacy, normalize_perf_overlay


def _check_destination(path):
    try:
        mode = path.lstat().st_mode
    except FileNotFoundError:
        return
    if stat.S_ISLNK(mode) or not stat.S_ISREG(mode):
        raise ValueError(f"Refusing non-regular destination: {path}")


def atomic_write(path, data):
    _check_destination(path)
    fd, temporary = tempfile.mkstemp(prefix=f".{path.name}.", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
        os.chmod(temporary, 0o644)
        _check_destination(path)
        os.replace(temporary, path)
    except BaseException:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass
        raise


def atomic_copy(source, destination, copy2=False):
    _check_destination(destination)
    fd, temporary = tempfile.mkstemp(prefix=f".{destination.name}.", dir=destination.parent)
    os.close(fd)
    try:
        if copy2:
            shutil.copy2(source, temporary)
        else:
            shutil.copyfile(source, temporary)
            os.chmod(temporary, stat.S_IMODE(source.stat().st_mode))
        _check_destination(destination)
        os.replace(temporary, destination)
    except BaseException:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "out/Drakengard")
    parser.add_argument("--clang-bin", type=Path)
    args = parser.parse_args()
    iso = args.iso.resolve()
    if fingerprint(iso)["sha256"] != expected("iso"):
        parser.error("Wrong ISO")
    runner = runner_executable(ROOT)
    if not runner.is_file():
        parser.error("Build the native runner first: " + str(runner))
    if args.out.is_symlink():
        parser.error("Refusing symlinked output directory")
    out = args.out.resolve()
    data = out / "data"
    if data.is_symlink():
        parser.error("Refusing symlinked data directory")
    if data.exists() and not data.is_dir():
        parser.error("Refusing non-directory data path")
    boot_elf = data / "boot.elf"
    if boot_elf.is_symlink():
        parser.error("Refusing symlinked data/boot.elf")
    if boot_elf.exists() and not boot_elf.is_file():
        parser.error("Refusing non-regular data/boot.elf")
    out.mkdir(parents=True, exist_ok=True)
    data.mkdir(exist_ok=True)
    config_dir = out / "config"
    if config_dir.is_symlink() or (config_dir.exists() and not config_dir.is_dir()):
        parser.error("Refusing unsafe config directory")
    config_dir.mkdir(exist_ok=True)
    ini_path = config_dir / "Drakengard.ini"
    try:
        _check_destination(ini_path)
    except ValueError as error:
        parser.error(str(error))
    work = ROOT / "work"
    legacy = [out / name for name in (
        "Drakengard.ini", "volume.txt", "gs-live-scale.txt",
        "config/controls.ini", "config/launcher.ini")]
    for path in [ini_path, *legacy]:
        try:
            mode = path.lstat().st_mode
        except FileNotFoundError:
            continue
        if stat.S_ISLNK(mode) or not stat.S_ISREG(mode):
            parser.error(f"Refusing unsafe config/legacy path: {path}")
    bindings_sources = []
    for bindings_name in ("Bindings.default_keyboard.ini", "Bindings.default_gamepad.ini"):
        bindings_source = ROOT / "config" / bindings_name
        if not (bindings_source.exists() or bindings_source.is_symlink()):
            continue
        if bindings_source.is_symlink() or not bindings_source.is_file():
            parser.error(f"Refusing unsafe bindings template: {bindings_source}")
        try:
            _check_destination(config_dir / bindings_name)
        except ValueError as error:
            parser.error(str(error))
        bindings_sources.append((bindings_source, config_dir / bindings_name))
    boot_elf.unlink(missing_ok=True)
    # A packaged executable needs a usable path even across Windows drives.
    try:
        disc_path = Path(os.path.relpath(iso, out)).as_posix()
    except ValueError:
        disc_path = iso.as_posix()
    try:
        ini = Ini.read(ROOT / "config/Drakengard.ini")
        ini.set("Firmware", "boot_elf", "data/boot.elf")
        ini.set("Firmware", "iso", disc_path)
        ini.replace_section("Firmware", "boot_elf=data/boot.elf\niso=" + disc_path)
        for stale in ("boot.elf", "boot-plan.bin", "hardware-state.bin", "Europe.bin", "Europe.mec"):
            (data / stale).unlink(missing_ok=True)
        if ini_path.exists():
            ini.merge_sections(Ini.read(ini_path), exclude={"Config", "Firmware"})
        else:
            migrate_legacy(ini, out)
        normalize_perf_overlay(ini)
        ini.validate()
        atomic_write(ini_path, ini.text().encode("utf-8"))
        for stale in legacy:
            if stale.exists() and stale != ini_path:
                stale.unlink()
        for bindings_source, bindings_destination in bindings_sources:
            if not bindings_destination.exists():
                atomic_copy(bindings_source, bindings_destination)
        if runner.suffix.lower() == ".exe":
            for dll in runner.parent.glob("*.dll"):
                atomic_copy(dll, out / dll.name)
            if args.clang_bin:
                for name in ["libc++.dll", "libunwind.dll", "libwinpthread-1.dll"]:
                    source = args.clang_bin / name
                    if source.is_file():
                        atomic_copy(source, out / name)
        target = out / ("Drakengard.exe" if runner.suffix.lower() == ".exe" else "Drakengard")
        atomic_copy(runner, target, copy2=True)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    if boot_elf.exists() or boot_elf.is_symlink():
        parser.error("Unexpected data/boot.elf remains in package")
    print(target)


if __name__ == "__main__":
    main()
