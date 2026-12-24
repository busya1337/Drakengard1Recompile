"""Local, untracked fingerprints for the supported experimental profile.

Enrollment is a trust decision. Hashing an input does not establish authenticity
or compatibility. Independently verify the revision before enrollment.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
PROFILE_MANIFEST = ROOT / "config/profile.json"
MANIFEST = ROOT / "work/fingerprints.json"
HEADER = ROOT / "work/fingerprints.h"
PROFILE = "SLES-52322-1.01"
KEYS = {"elf", "iso", "kernel_image"}


def read_manifest(path=PROFILE_MANIFEST):
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        hashes = data.get("sha256") if isinstance(data, dict) else None
        sizes = data.get("input_sizes") if isinstance(data, dict) else None
        if (data.get("schema") != 1 or data.get("profile") != PROFILE
                or not isinstance(hashes, dict) or set(hashes) != KEYS
                or any(not isinstance(value, str) or not re.fullmatch(r"[0-9a-f]{64}", value)
                       for value in hashes.values())
                or ("input_sizes" in data and (
                    not isinstance(sizes, dict)
                    or any(type(value) is not int or value <= 0 for value in sizes.values())))):
            raise ValueError
        return hashes
    except (OSError, UnicodeError, json.JSONDecodeError, AttributeError, ValueError, TypeError) as error:
        raise ValueError("Invalid public fingerprint manifest") from error


def expected(key):
    try:
        return read_manifest()[key]
    except (KeyError, ValueError) as error:
        raise ValueError("Missing or invalid public profile fingerprints") from error


def write_header():
    hashes = read_manifest()
    text = "// Generated locally from the public profile.\n#pragma once\n"
    for key, name in (("elf", "LocalElfSha256"), ("iso", "LocalIsoSha256")):
        text += f'inline constexpr char {name}[] = "{hashes[key]}";\n'
    HEADER.parent.mkdir(parents=True, exist_ok=True)
    if not HEADER.exists() or HEADER.read_text(encoding="utf-8") != text:
        HEADER.write_text(text, encoding="utf-8")
    # Migrate an existing local extraction only after matching the enrolled hash.
    target = ROOT / "work/local_input/boot.elf"
    if target.exists():
        if digest(target.read_bytes()) != hashes["elf"]:
            raise ValueError("Local probe ELF differs from enrolled fingerprint")
        return
    for candidate in sorted((ROOT / "work").glob("extracted-*/*")):
        if candidate.is_file() and candidate.stat().st_size == 4873284:
            data = candidate.read_bytes()
            if digest(data) == hashes["elf"]:
                target.parent.mkdir(parents=True, exist_ok=True)
                with target.open("xb") as stream:
                    stream.write(data)
                return



def digest(data):
    return hashlib.sha256(data).hexdigest()


def enroll(iso):
    # This profile uses reviewed extents for one revision only. A matching serial
    # alone cannot establish compatibility. The caller must independently verify it.
    from intake import fingerprint, inspect_elf
    from kernel_image import translation_elf
    iso_meta = fingerprint(iso)
    if iso_meta["size"] != 4443832320:
        raise ValueError("Unexpected ISO size for this profile")
    with iso.open("rb") as stream:
        stream.seek(287 * 2048)
        elf = stream.read(4873284)
    if len(elf) != 4873284 or elf[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("Unexpected boot ELF extent")
    # Parse the boot ELF through the same structural checks used by the build.
    import struct
    _, machine, _, _, phoff, _, _, _, phsize, phnum, *_ = struct.unpack_from("<HHIIIIIHHHHHH", elf, 16)
    if machine != 8 or phsize != 32 or not phnum or phoff + phnum * 32 > len(elf):
        raise ValueError("Invalid MIPS program headers")
    segments = [struct.unpack_from("<8I", elf, phoff + n * 32) for n in range(phnum)]
    regions = []
    for source, destination, size in ((0x0051BFA0, 0x80076000, 0x740),
                                       (0x0051C6E0, 0x00082000, 0x28),
                                       (0x0051C770, 0x80075000, 0x330)):
        (segment,) = [s for s in segments if s[0] == 1 and
                      s[2] <= source and source + size <= s[2] + s[4]]
        offset = segment[1] + source - segment[2]
        code = elf[offset:offset + size]
        if len(code) != size:
            raise ValueError("Invalid kernel copy bounds")
        regions.append((destination, code))
    hashes = {"iso": iso_meta["sha256"], "elf": digest(elf),
              "kernel_image": digest(translation_elf(regions, 0x80076000))}
    return hashes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    enroll_parser = sub.add_parser("enroll")
    enroll_parser.add_argument("--iso", required=True, type=Path)
    enroll_parser.add_argument("--confirm-revision", required=True, choices=[PROFILE])
    sub.add_parser("header")
    args = parser.parse_args()
    if args.command == "enroll":
        hashes = enroll(args.iso)
        for key, value in hashes.items():
            if value != expected(key):
                parser.error(f"{key} does not match the public profile")
        if MANIFEST.exists():
            try:
                existing = json.loads(MANIFEST.read_text(encoding="utf-8"))
            except (OSError, ValueError):
                parser.error("Existing local fingerprint record is invalid")
            if existing.get("sha256") != hashes:
                parser.error("Existing local fingerprint record differs")
            write_header()
            return
        MANIFEST.parent.mkdir(parents=True, exist_ok=True)
        with MANIFEST.open("x", encoding="utf-8") as stream:
            from intake import relative_label
            inputs = {"iso": relative_label(args.iso.resolve(), ROOT)}
            json.dump({"schema": 1, "profile": PROFILE, "sha256": hashes,
                       "inputs": {key: value for key, value in inputs.items() if value is not None}},
                      stream, indent=2)
            stream.write("\n")
    write_header()


if __name__ == "__main__":
    main()
