import csv
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from mmi_isa_inventory import _ERROR, verify_inventory


def _pmulth(rs, rt, rd):
    return (0x1C << 26) | (rs << 21) | (rt << 16) | (rd << 11) | (0x1C << 6) | 9


def _elf(sections, load_segments=None, duplicate_load=False):
    names = bytearray(b"\0.shstrtab\0")
    name_offsets = []
    for section in sections:
        name_offsets.append(len(names))
        names.extend(section[0].encode("ascii") + b"\0")
    text_offset = 0x100
    content = b"".join(struct.pack("<I", word) for _, _, words, _, _ in
                       (section[:5] for section in sections)
                      for word in words)
    if not content:
        content = bytes(4)
    image = bytearray(text_offset + len(content))
    cursor = text_offset
    shdrs = [bytes(40)]
    base = sections[0][1]
    for index, section in enumerate(sections):
        name, address, words, flags, kind = section[:5]
        section_offset = section[5] if len(section) == 6 else cursor
        body = b"".join(struct.pack("<I", word) for word in words)
        if body:
            image[section_offset:section_offset + len(body)] = body
        shdrs.append(struct.pack(
            "<10I", name_offsets[index], kind, flags, address, section_offset,
            len(body), 0, 0, 4, 0,
        ))
        cursor += len(body)
    names_offset = len(image)
    image.extend(names)
    image.extend(bytes((-len(image)) % 4))
    section_offset = len(image)
    shdrs.append(struct.pack(
        "<10I", 1, 3, 0, 0, names_offset, len(names), 0, 0, 1, 0
    ))
    image.extend(b"".join(shdrs))
    image[:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
    if load_segments is None:
        load_segments = [
            (1, text_offset, base, base, len(content), len(content), 5, 0x100)
        ]
    if duplicate_load:
        load_segments = list(load_segments) + [load_segments[0]]
    struct.pack_into(
        "<HHIIIIIHHHHHH", image, 16, 2, 8, 1, base, 52, section_offset,
        0, 52, 32, len(load_segments), 40, len(shdrs), len(shdrs) - 1,
    )
    for index, load in enumerate(load_segments):
        struct.pack_into("<8I", image, 52 + index * 32, *load)
    return bytes(image)


def _map(path, rows):
    with path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("Name", "Start", "End", "Size"))
        for start, end in rows:
            writer.writerow((f"fn_{start:08X}", hex(start), hex(end), end - start))


def _unit(directory, owner, records=(), body="", prefix="fn_unit"):
    path = directory / f"{prefix}_0x{owner:x}.cpp"
    text = "".join(
        f"// 0x{pc:x}: 0x{word:08x} pmulth synthetic\n"
        for pc, word in records
    )
    path.write_text(text + body, encoding="utf-8")
    return path


def _verify(root, sections, ranges, original_records, staged_records=None,
            original_bodies=None, staged_bodies=None, staged_extras=(),
            missing_staged=(), duplicate_load=False, load_segments=None):
    staged_records = original_records if staged_records is None else staged_records
    original_bodies = {} if original_bodies is None else original_bodies
    staged_bodies = original_bodies if staged_bodies is None else staged_bodies
    image = root / "synthetic.elf"
    map_path = root / "synthetic.csv"
    original_dir = root / "original"
    staged_dir = root / "staged"
    original_dir.mkdir(exist_ok=True)
    staged_dir.mkdir(exist_ok=True)
    image.write_bytes(_elf(sections, load_segments, duplicate_load))
    _map(map_path, ranges)
    original = [
        _unit(original_dir, owner, records, original_bodies.get(owner, ""))
        for owner, records in original_records.items()
    ]
    staged = [
        _unit(staged_dir, owner, records, staged_bodies.get(owner, ""))
        for owner, records in staged_records.items()
    ]
    staged.extend(_unit(staged_dir, owner, records, prefix="stale")
                   for owner, records in staged_extras)
    for path in staged:
        if any(f"_0x{owner:x}.cpp" in path.name for owner in missing_staged):
            path.unlink()
    verify_inventory(image, map_path, original, staged)


def _must_reject(root, sections, ranges, original_records, staged_records=None,
                 original_bodies=None, staged_bodies=None, staged_extras=(),
                 missing_staged=(), duplicate_load=False, load_segments=None):
    try:
        _verify(root, sections, ranges, original_records, staged_records,
                original_bodies, staged_bodies, staged_extras, missing_staged,
                duplicate_load, load_segments)
    except ValueError as error:
        assert str(error) == _ERROR
        return
    raise AssertionError("invalid synthetic MMI inventory was accepted")


def run():
    with tempfile.TemporaryDirectory(prefix="mmi-inventory-") as directory:
        root = Path(directory)
        first, second = _pmulth(1, 2, 3), _pmulth(4, 5, 6)
        sections = [(".text", 0x1000, (0, first, second, 0), 6, 1)]
        ranges = [(0x1000, 0x1008), (0x1008, 0x1010)]
        records = {
            0x1000: [(0x1004, first)],
            0x1008: [(0x1008, second)],
        }
        _verify(root, sections, ranges, records)

        one_target = {0x1000: [(0x1000, first)]}
        same_bytes_alias = [
            (".text", 0x1000, (first, 0, 0, 0), 6, 1),
            (".alias", 0x1000, (first,), 2, 1),
        ]
        _verify(root, same_bytes_alias, [(0x1000, 0x1010)], one_target)

        conflicting_alias = [
            (".text", 0x1000, (first, 0, 0, 0), 6, 1),
            (".alias", 0x1000, (second,), 2, 1),
        ]
        _must_reject(root, conflicting_alias, [(0x1000, 0x1010)], one_target)

        # The executable section's file offset must agree with the unique
        # executable PT_LOAD mapping for the same virtual address.
        bad_load_mapping = [(".text", 0x1000, (first, 0, 0, 0), 6, 1, 0x104)]
        _must_reject(root, bad_load_mapping, [(0x1000, 0x1010)], one_target)
        _must_reject(
            root, [(".text", 0x1000, (first, 0, 0, 0), 6, 1)],
            [(0x1000, 0x1010)], one_target, duplicate_load=True,
        )
        base_load = (1, 0x100, 0x1000, 0x1000, 16, 16, 5, 0x100)
        conflicting_load = (1, 0x104, 0x1000, 0x1000, 4, 4, 5, 4)
        _must_reject(
            root, [(".text", 0x1000, (first, 0, 0, 0), 6, 1)],
            [(0x1000, 0x1010)], one_target,
            load_segments=[base_load, conflicting_load],
        )
        partial_nonexec_load = (1, 0x104, 0x1004, 0x1004, 4, 4, 4, 4)
        _must_reject(
            root, [(".text", 0x1000, (first, 0, 0, 0), 6, 1)],
            [(0x1000, 0x1010)], one_target,
            load_segments=[base_load, partial_nonexec_load],
        )
        zero_fill_load = (1, 0x100, 0x1004, 0x1004, 0, 4, 5, 1)
        _must_reject(
            root, [(".text", 0x1000, (first, 0, 0, 0), 6, 1)],
            [(0x1000, 0x1010)], one_target,
            load_segments=[base_load, zero_fill_load],
        )

        _must_reject(root, sections, ranges, {0x1000: [(0x1004, first)]})
        _must_reject(
            root, sections, ranges,
            {0x1000: [(0x1004, first)], 0x1008: [(0x1008, first)]},
        )
        _must_reject(
            root, sections, ranges,
            {0x1000: [(0x1004, first), (0x1004, first)],
             0x1008: [(0x1008, second)]},
        )
        _must_reject(
            root, sections, ranges,
            {0x1000: [(0x1008, second)], 0x1008: [(0x1004, first)]},
        )
        _must_reject(
            root, sections, [(0x1000, 0x1010)],
            {0x1000: [(0x1008, second), (0x1004, first)]},
        )
        _must_reject(
            root, sections, ranges, records,
            {0x1000: [], 0x1008: [(0x1008, second)]},
        )
        altered_body = {0x1000: "void altered() { unrelated(); }\n"}
        _must_reject(
            root, sections, ranges,
            {0x1000: [], 0x1008: [(0x1008, second)]},
            records, altered_body,
        )
        _must_reject(
            root, sections, ranges, records,
            {0x1000: [], 0x1008: [(0x1008, second)]},
            {}, altered_body,
        )
        _must_reject(
            root, sections, ranges, records,
            staged_extras=[(0x1000, [(0x1004, first)])],
        )
        _must_reject(root, sections, ranges, records, missing_staged=[0x1000])

        # A map owner contained by a PS2Recomp VU section is intentionally absent
        # from EE owner units because that ABI section uses the VU ISA.
        vu_sections = [
            (".text", 0x1000, (first, 0), 6, 1),
            (".vutext", 0x1008, (second, 0), 6, 1),
        ]
        _verify(root, vu_sections, [(0x1000, 0x1008), (0x1008, 0x1010)],
                {0x1000: [(0x1000, first)]})

        _must_reject(
            root, sections, [(0x1000, 0x1010)],
            {0x1000: [(0x1004, first)], 0x1008: [(0x1008, second)]},
        )
        _must_reject(
            root, vu_sections, [(0x1000, 0x1010)],
            {0x1000: [(0x1000, first)]},
        )

        # Empty target inventories are valid but every mapped owner still exists.
        zero_sections = [(".text", 0x2000, (0, 0, 0, 0), 6, 1)]
        _verify(root, zero_sections, [(0x2000, 0x2010)], {0x2000: []})
        # Arbitrary non-target C++ cannot be authenticated by an ISA inventory.

        # A branch immediately before a supported target makes it a delay slot.
        branch = 0x10000000
        delay_sections = [(".text", 0x3000, (branch, first, 0, 0), 6, 1)]
        _must_reject(
            root, delay_sections, [(0x3000, 0x3010)],
            {0x3000: [(0x3004, first)]},
        )
        split_delay_sections = [
            (".text.first", 0x4000, (branch,), 6, 1),
            (".text.second", 0x4004, (first,), 6, 1),
        ]
        _must_reject(
            root, split_delay_sections, [(0x4000, 0x4004), (0x4004, 0x4008)],
            {0x4004: [(0x4004, first)]},
        )

        # Failed diagnostics are generic and never include source or ELF values.
        bad_map = root / "bad.csv"
        _map(bad_map, [(0x1000, 0x1008)])
        image = root / "synthetic.elf"
        image.write_bytes(_elf(sections))
        try:
            verify_inventory(image, bad_map, [], [])
        except ValueError as error:
            assert str(error) == _ERROR
        else:
            raise AssertionError("malformed owner set was accepted")


class MmiInventoryContractTests(unittest.TestCase):
    def test_inventory_contracts(self):
        run()


if __name__ == "__main__":
    run()
