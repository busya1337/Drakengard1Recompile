"""Fail-closed local ELF-to-generated-owner MMI inventory validation."""

import argparse
import bisect
import csv
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from intake import ROOT, inspect_elf
from lift import validate_map
from local_fingerprints import expected
from mmi_isa_prepare import _decode_supported_word, _instruction_records
from translate_pal import WIDE_PATCHES, apply_guarded_patches

_ERROR = "MMI inventory validation failed"
_OWNER_SUFFIX = re.compile(r"_0x([0-9a-fA-F]+)\.cpp$")
_SHF_EXECINSTR = 0x4
_SHT_PROGBITS = 1
_SHT_STRTAB = 3
_SHT_NOBITS = 8


def _fail():
    raise ValueError(_ERROR)


def _section_inventory(image):
    metadata = inspect_elf(image)
    data = Path(image).read_bytes()
    if len(data) != metadata["size"] or hashlib.sha256(data).hexdigest() != metadata["sha256"]:
        _fail()
    if len(data) < 52:
        _fail()
    header = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    section_offset, section_size, section_count, names_index = (
        header[5], header[10], header[11], header[12]
    )
    if (section_size != 40 or not section_count or names_index >= section_count or
            section_offset < 52 or section_offset + section_count * section_size > len(data)):
        _fail()
    names_header = struct.unpack_from("<10I", data, section_offset + names_index * section_size)
    if names_header[1] != _SHT_STRTAB:
        _fail()
    names_offset, names_size = names_header[4], names_header[5]
    if names_offset + names_size > len(data):
        _fail()
    names = data[names_offset:names_offset + names_size]
    sections = []
    file_sections = []
    for index in range(section_count):
        name_offset, kind, flags, address, offset, size, *_ = struct.unpack_from(
            "<10I", data, section_offset + index * section_size
        )
        if name_offset >= len(names):
            _fail()
        name_end = names.find(b"\0", name_offset)
        if name_end < 0:
            _fail()
        name = names[name_offset:name_end].decode("ascii")
        if address + size > 2**32:
            _fail()
        if kind != _SHT_NOBITS:
            if offset + size > len(data):
                _fail()
            if size:
                file_sections.append({
                    "start": address, "end": address + size,
                    "offset": offset, "name": name,
                })
        if not flags & _SHF_EXECINSTR:
            continue
        excluded = (
            name == ".vutext" or name.startswith(".vutext.") or
            name == ".DVP.overlay" or name.startswith(".DVP.overlay.")
        )
        if excluded:
            sections.append({
                "start": address, "end": address + size, "excluded": True,
            })
            continue
        if (kind != _SHT_PROGBITS or address % 4 or offset % 4 or size % 4):
            _fail()
        sections.append({
            "start": address, "end": address + size, "offset": offset,
            "excluded": False,
        })
    code_sections = sorted(
        (section for section in sections if not section["excluded"] and
         section["start"] < section["end"]),
        key=lambda section: section["start"],
    )
    if any(left["end"] > right["start"] for left, right in zip(code_sections, code_sections[1:])):
        _fail()
    for code in code_sections:
        intersecting_loads = [
            segment for segment in metadata["load_segments"]
            if segment["memsz"] and
            segment["vaddr"] < code["end"] and
            code["start"] < segment["vaddr"] + segment["memsz"]
        ]
        if len(intersecting_loads) != 1:
            _fail()
        segment = intersecting_loads[0]
        if (not segment["flags"] & 1 or
                segment["vaddr"] > code["start"] or
                code["end"] > segment["vaddr"] + segment["filesz"] or
                segment["offset"] + code["start"] - segment["vaddr"] != code["offset"] or
                segment["offset"] + code["end"] - segment["vaddr"] > len(data)):
            _fail()
        for other in file_sections:
            start = max(code["start"], other["start"])
            end = min(code["end"], other["end"])
            if start >= end:
                continue
            code_offset = code["offset"] + start - code["start"]
            other_offset = other["offset"] + start - other["start"]
            if data[code_offset:code_offset + end - start] != \
                    data[other_offset:other_offset + end - start]:
                _fail()
    return data, metadata, sections, code_sections


def _read_map(map_path, metadata, sections):
    validate_map(map_path, metadata)
    with Path(map_path).open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        if reader.fieldnames != ["Name", "Start", "End", "Size"]:
            _fail()
        rows = list(reader)
    owners = {}
    section_by_owner = {}
    for row in rows:
        try:
            start, end = int(row["Start"], 0), int(row["End"], 0)
        except (TypeError, ValueError):
            _fail()
        if row["Name"] != f"fn_{start:08X}" or start in owners:
            _fail()
        matches = [
            section for section in sections
            if section["start"] <= start and end <= section["end"]
        ]
        if len(matches) != 1:
            _fail()
        owners[start] = []
        section_by_owner[start] = matches[0]
    return rows, owners, section_by_owner


def _delayed_transfer(word):
    opcode = word >> 26
    rs, function = (word >> 21) & 31, word & 63
    return (
        opcode in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23, 29) or
        (opcode == 0 and function in (8, 9)) or
        (opcode in (16, 17, 18) and rs == 8)
    )


def _expected_annotations(image, map_path):
    data, metadata, sections, code_sections = _section_inventory(image)
    rows, owners, section_by_owner = _read_map(map_path, metadata, sections)
    row_ranges = [(int(row["Start"], 0), int(row["End"], 0)) for row in rows]
    row_starts = [start for start, _ in row_ranges]
    code_words = {}
    targets = []
    for section in code_sections:
        for offset in range(section["offset"], section["offset"] + section["end"] - section["start"], 4):
            pc = section["start"] + offset - section["offset"]
            word = struct.unpack_from("<I", data, offset)[0]
            if pc in code_words:
                _fail()
            code_words[pc] = word
            if _decode_supported_word(word, "MMI inventory") is not None:
                targets.append((pc, word))
    for pc, word in sorted(targets):
        row_index = bisect.bisect_right(row_starts, pc) - 1
        if row_index < 0 or pc >= row_ranges[row_index][1]:
            _fail()
        owner = row_ranges[row_index][0]
        if section_by_owner[owner]["excluded"]:
            _fail()
        previous = code_words.get(pc - 4)
        if previous is not None and _delayed_transfer(previous):
            _fail()
        owners[owner].append((pc, word))
    return {owner: items for owner, items in owners.items()
            if not section_by_owner[owner]["excluded"]}


def _owner_sources(paths, expected_owners):
    actual = {}
    seen_paths = set()
    for source in paths:
        path = Path(source)
        if path in seen_paths or not path.is_file() or path.is_symlink():
            _fail()
        seen_paths.add(path)
        if path.name == "register_functions.cpp":
            owner = None
        else:
            if path.stem.startswith("entry_"):
                _fail()
            match = _OWNER_SUFFIX.search(path.name)
            if match is None:
                _fail()
            owner = int(match[1], 16)
        if owner is None:
            if _source_targets(path):
                _fail()
            continue
        actual.setdefault(owner, []).append(_source_targets(path))
    if set(actual) != set(expected_owners) or any(
        len(items) != 1 for items in actual.values()
    ):
        _fail()
    for owner, expected in expected_owners.items():
        if actual[owner][0] != expected:
            _fail()


def _source_targets(path):
    text = Path(path).read_text(encoding="utf-8")
    records = _instruction_records(text, "MMI inventory")
    return [(record["pc"], record["word"]) for record in records
            if record["kind"] is not None]


def verify_inventory(image, map_path, original_units, staged_units):
    """Compare exact ELF targets with both original and configured owner units."""
    try:
        expected_owners = _expected_annotations(image, map_path)
        _owner_sources(original_units, expected_owners)
        _owner_sources(staged_units, expected_owners)
    except Exception:
        raise ValueError(_ERROR) from None


def _local_inputs(kind, root):
    root = Path(root)
    if kind == "guest":
        boot = root / "work/local_input/boot.elf"
        wide = root / "work/wide.elf"
        boot_metadata = inspect_elf(boot)
        if len(WIDE_PATCHES) != 5 or boot_metadata["sha256"] != expected("elf"):
            _fail()
        boot_bytes = boot.read_bytes()
        if hashlib.sha256(boot_bytes).hexdigest() != boot_metadata["sha256"]:
            _fail()
        derived = apply_guarded_patches(boot_bytes)
        wide_bytes = wide.read_bytes()
        if derived != wide_bytes:
            _fail()
        wide_metadata = inspect_elf(wide)
        if (wide_metadata["size"] != len(derived) or
                wide_metadata["sha256"] != hashlib.sha256(derived).hexdigest()):
            _fail()
        return wide, root / "work/functions-rus.csv", root / "generated/lift-011"
    if kind == "kernel":
        image_dir = root / "work/kernel-image-002"
        image = image_dir / "kernel.elf"
        provenance = json.loads((image_dir / "provenance.json").read_text(encoding="utf-8"))
        metadata = inspect_elf(image)
        if (provenance["source_sha256"] != expected("elf") or
                provenance["image"]["sha256"] != metadata["sha256"] or
                metadata["sha256"] != expected("kernel_image")):
            _fail()
        return image, image_dir / "functions-005.csv", root / "generated/kernel-005"
    _fail()


def verify_local(kind, root, staged_manifest):
    """Verify provenance, map ownership and the original/configured source sets."""
    try:
        image, map_path, original_dir = _local_inputs(kind, root)
        staged = [line for line in Path(staged_manifest).read_text(encoding="utf-8").splitlines()
                  if line]
        verify_inventory(image, map_path, original_dir.glob("*.cpp"), staged)
    except Exception:
        raise ValueError(_ERROR) from None


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("guest", "kernel"))
    parser.add_argument("root", type=Path)
    parser.add_argument("staged_manifest", type=Path)
    args = parser.parse_args(argv)
    try:
        verify_local(args.kind, args.root, args.staged_manifest)
    except Exception:
        print(_ERROR, file=sys.stderr)
        return 2
    print("MMI inventory verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
