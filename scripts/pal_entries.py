"""Bind indirect entry points inside functions without changing their normal entry."""

import csv
import re
import struct
from pathlib import Path

from pal_delay_slots import repair


def register_entries():
    b = Path("work/wide.elf").read_bytes()
    d = Path("generated/lift-011")
    reg = d / "register_functions.cpp"
    s = reg.read_text()
    known = {int(x, 16) for x in re.findall(r"// 0x([a-fA-F0-9]+)", s)}
    refs = {
        v
        for (v,) in struct.iter_unpack("<I", b[2255488 : 2255488 + 2276452])
        if 0x120000 <= v < 0x3459AC and not v % 4
    }
    refs = {
        pc
        for pc in refs
        if struct.unpack_from("<I", b, pc - 0x120000 + 4096)[0] == 0x03E00008
    }
    refs.update([0x323470, 0x30A0B8, 0x30D088, 0x304D50])
    refs.add(0x2625C0)
    print("extra", len(refs - known))
    more = []
    with Path("work/functions-rus.csv").open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    for r in rows:
        a, end = int(r["Start"], 0), int(r["End"], 0)
        targets = [pc for pc in range(a + 4, end, 4) if pc in refs and pc not in known]
        if not targets:
            continue
        name = f"fn_{a:08X}_0x{a:x}"
        p = d / (name + ".cpp")
        text = p.read_text()
        for pc in targets:
            mark = f"    // 0x{pc:x}:"
            if (
                mark not in text
                or "(Delay Slot)" in text.split(mark)[1].splitlines()[0]
            ):
                continue
            label = f"pal_entry_{pc:x}"
            line = f"    if (ctx->pc == 0x{pc:x}u) goto {label};\n"
            text = text.replace(
                "PS2Runtime *runtime) {\n", "PS2Runtime *runtime) {\n" + line, 1
            )
            if line not in text:
                raise ValueError(f"Unknown code generator signature {name}")
            text = text.replace(mark, f"{label}:\n" + mark, 1)
            more.append(
                f"        g_ps2RecompiledFunctionTable[{(pc - 0x120000) // 4}] = {name}; // 0x{pc:x}\n"
            )
        if text != p.read_text():
            p.write_text(text)
    # Some aligned callback targets follow one to four padding NOPs.
    # The generated function already executes the same body from its start.
    for r in rows:
        a, end = int(r["Start"], 0), int(r["End"], 0)
        if a not in known:
            continue
        pc = a
        while (
            pc + 4 < end
            and pc - a < 16
            and not struct.unpack_from("<I", b, pc - 0x11F000)[0]
        ):
            pc += 4
        if (
            pc == a
            or pc in refs
            or pc in known
            or not struct.unpack_from("<I", b, pc - 0x11F000)[0]
        ):
            continue
        more.append(
            f"        g_ps2RecompiledFunctionTable[{(pc - 0x120000) // 4}] = fn_{a:08X}_0x{a:x}; // 0x{pc:x}\n"
        )
    if more:
        reg.write_text(
            s.replace(
                "    GeneratedFunctionTableInitializer() {\n",
                "    GeneratedFunctionTableInitializer() {\n" + "".join(more),
            )
        )
    # The PAL frame wait calls a timer callback then polls a RAM flag.
    # Charge the taken back edge only. The scheduler still checks all events
    # and every trip through the loop executes the original guest callback.
    poll = d / "fn_0027F118_0x27f118.cpp"
    body = poll.read_text()
    edge = "ctx->pc = 0x27F1B8u;\n            if (runtime->eeCheckpointDue())"
    if body.count(edge) != 1 or "// 0x27f1e4: 0x1440fff4" not in body:
        raise ValueError("Unexpected PAL frame wait loop")
    poll.write_text(body.replace(edge, edge.replace("Due()", "Due(1024u)")))
    repair(Path.cwd())
    print("added", len(more))
