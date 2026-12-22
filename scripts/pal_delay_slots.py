"""Repair delayed ADDIU SP across PAL map splits, also for incremental builds."""

import argparse
import csv
import struct
from pathlib import Path


def repair(root: Path, *, incremental: bool = False):
    elf = (root / "work/wide.elf").read_bytes()
    source = root / "generated/lift-011"
    table = (source / "register_functions.cpp").read_text()
    edits = {}
    count = 0
    with (root / "work/functions-rus.csv").open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    for row in rows:
        slot = int(row["End"], 0)
        if not 0x120004 <= slot < 0x3459AC:
            continue
        pc = slot - 4
        branch, allocation = struct.unpack_from("<II", elf, pc - 0x120000 + 4096)
        # BEQ, BNE, BGEZ. Branch-likely and link instructions are excluded.
        if branch >> 26 not in (4, 5) and branch & 0xFC1F0000 != 0x04010000:
            continue
        if allocation >> 16 != 0x27BD or not allocation & 0x8000:
            continue
        count += 1
        target = slot + 4 * (branch & 0xFFFF)
        start = int(row["Start"], 0)
        name = f"fn_{start:08X}_0x{start:x}.cpp"
        units = [source / name]
        if incremental:
            for build in (root / "build/native", root / "build/linux/native"):
                units.extend(build.glob(f"guest_*/{name}"))
        for path in units:
            text = path.read_text()
            # Branch taken: resume at the existing interior entry after
            # executing the delayed stack adjustment. On fallthrough, resume
            # at the next unit's prologue which already performs that adjustment.
            marker = f"        if (branch_taken_0x{pc:x}) {{"
            old = f"    ctx->pc = 0x{slot + 4:X}u;\n}}"
            new = f"    ctx->pc = 0x{slot:X}u;\n}}"
            code = (
                f"{marker}\n"
                f"            // PAL split delay slot at 0x{slot:x}\n"
                f"            SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), "
                f"{allocation | 0xFFFF0000}u));"
            )
            if code in text and new in text:
                continue
            if (
                text.count(marker) != 1
                or text.count(old) != 1
                or f"// 0x{pc:x}: 0x{branch:x} " not in text
                or f"ctx->pc = 0x{target:X}u;" not in text
                or f"// 0x{target:x}\n" not in table
                or f"// 0x{slot:x}\n" not in table
            ):
                raise ValueError(f"Unexpected PAL split near 0x{slot:x} in {path}")
            edits[path] = text.replace(marker, code).replace(old, new)
    if count != 11:
        raise ValueError(f"Unexpected number of PAL split delay slots: {count}")
    for path, text in edits.items():
        path.write_text(text)
    print(f"PAL split delay slots: {count}, updated units: {len(edits)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Local translation checkout")
    repair(parser.parse_args().root, incremental=True)
