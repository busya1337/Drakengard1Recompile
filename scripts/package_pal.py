"""Package a private native build. Never publish this output directory."""
from local_fingerprints import expected

import argparse
import os
import shutil
from pathlib import Path

from intake import ROOT, fingerprint




def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "out/Drakengard")
    parser.add_argument("--clang-bin", type=Path)
    args = parser.parse_args()
    iso = args.iso.resolve()
    if fingerprint(iso)["sha256"] != expected("iso"):
        parser.error("Wrong ISO")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    data = out / "data"
    data.mkdir(exist_ok=True)
    work = ROOT / "work"
    elf = work / "local_input/boot.elf"
    if fingerprint(elf)["sha256"] != expected("elf"):
        parser.error("Wrong ELF")
    shutil.copyfile(elf, data / elf.name)
    # A packaged executable needs a usable path even across Windows drives.
    try:
        disc_path = Path(os.path.relpath(iso, out)).as_posix()
    except ValueError:
        disc_path = iso.as_posix()
    config = ["data/" + elf.name, disc_path]
    for name in [
        "iop-boot-plan-001/boot-plan.bin",
        "iop-hardware-002/hardware-state.bin",
        "pcsx2-reference/bios/Europe.bin",
        "pcsx2-reference/bios/Europe.mec",
    ]:
        source = work / name
        shutil.copyfile(source, data / source.name)
        config.extend(["data/" + source.name, fingerprint(source)["sha256"]])
    (out / "Drakengard.ini").write_text("\n".join(config) + "\n", encoding="utf-8")
    for name, value in (("volume.txt", "5"), ("gs-live-scale.txt", "1")):
        setting = out / name
        if not setting.exists():
            setting.write_text(value + "\n", encoding="ascii")
    build = ROOT / "build/native/ps2xRuntime"
    for dll in build.glob("*.dll"):
        shutil.copyfile(dll, out / dll.name)
    if args.clang_bin:
        for name in ["libc++.dll", "libunwind.dll", "libwinpthread-1.dll"]:
            source = args.clang_bin / name
            if source.is_file():
                shutil.copyfile(source, out / name)
    shutil.copyfile(build / "ps2EntryRunner.exe", out / "Drakengard.exe")
    print(out / "Drakengard.exe")


if __name__ == "__main__":
    main()
