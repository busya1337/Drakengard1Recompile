"""Prepare the local PAL BIOS and disc modules. Only hashes and register settings are public."""

import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

from local_fingerprints import expected
from intake import ROOT, fingerprint
from kernel_image import translation_elf

from romdir import inspect_romfs


def mec_for_romver(romver):
    if not romver.startswith(b"0200E"):
        raise ValueError("Unsupported BIOS ROMVER")
    return b"\x03\x06\x02\x00"


def mec_from_bios(bios_bytes, entries):
    (entry,) = [item for item in entries if item["name"] == "ROMVER"]
    start, size = entry["offset"], entry["size"]
    return mec_for_romver(bios_bytes[start : start + size])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ["iso", "bios"]:
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    subprocess.run(
        [sys.executable, str(ROOT / "scripts/prepare_rus.py"), str(args.iso)],
        check=True,
    )
    if fingerprint(args.bios)["sha256"] != expected("bios"):
        parser.error("Expected tested European BIOS v2.00")
    work = ROOT / "work"

    def save(name, data):
        target = work / name
        target.parent.mkdir(exist_ok=True, parents=True)
        if target.exists():
            if target.read_bytes() != data:
                raise ValueError(f"Conflicting file: {target}")
        else:
            with target.open("xb") as f:
                f.write(data)
        return target

    bios = args.bios.read_bytes()
    entries = inspect_romfs(bios, 0x2740)
    try:
        mec = mec_from_bios(bios, entries)
    except (ValueError, KeyError) as error:
        parser.error(str(error))
    if hashlib.sha256(mec).hexdigest() != expected("mec"):
        parser.error("Generated MEC does not match the supported profile")
    (entry,) = [e for e in entries if e["name"] == "KERNEL"]
    if entry["sha256"] != expected("bios_kernel"):
        parser.error("Unexpected BIOS kernel")
    kernel = bios[entry["offset"] : entry["offset"] + entry["size"]]
    image = save(
        "ee-bios-kernel-001/sif.elf",
        translation_elf([(0x80000000, kernel)], 0x80006240),
    )
    if fingerprint(image)["sha256"] != expected("bios_image"):
        parser.error("Unexpected firmware translation image")
    save(
        "bios-romdir-001/manifest.json",
        json.dumps(dict(entries=entries, input_sha256=expected("bios"))).encode(),
    )
    rom = save("pcsx2-reference/bios/Europe.bin", bios)
    save("pcsx2-reference/bios/Europe.mec", mec)
    # Passive ICFG and DMA gate from the reviewed PAL RU profile.
    hardware = save(
        "iop-hardware-002/hardware-state.bin",
        b"D1HW001\0" + struct.pack("<IIIII", 2, 0x1F801450, 1, 0x1F801578, 1),
    )
    if fingerprint(hardware)["sha256"] != expected("hardware_state"):
        parser.error("Unexpected hardware state")
    with args.iso.open("rb") as f:
        f.seek(2704 * 2048)
        update = save("IOPRP280.IMG", f.read(269889))
    plan = work / "iop-boot-plan-001"
    if not plan.exists():
        subprocess.run(
            [
                sys.executable,
                str(ROOT / "scripts/prepare_iop_boot.py"),
                "--input-complete",
                "--base-rom",
                str(rom),
                "--base-romdir-offset",
                "0x2740",
                "--update",
                str(update),
                "--output",
                str(plan),
            ],
            check=True,
        )
    if (
        fingerprint(plan / "boot-plan.bin")["sha256"]
        != expected("boot_plan")
    ):
        parser.error("Unexpected IOP plan")
    print("Local inputs ready")


if __name__ == "__main__":
    main()
