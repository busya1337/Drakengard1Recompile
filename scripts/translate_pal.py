"""Generate experimental PAL maps and native translation units from private inputs."""
from local_fingerprints import expected

import hashlib
import os
import re
import struct
import subprocess
from pathlib import Path as P

from build_paths import executable_command, recompiler_executable, relative_to_root
from intake import ROOT, inspect_elf
from lift import validate_map
from pal_entries import register_entries


WIDE_PATCHES = (
    (0x30101C, 0, 0x3C013F40),
    (0x301028, 0, 0x4481F000),
    (0x30102C, 0, 0x461EC602),
    (0x264980, 0x3C0143A0, 0x3C0143D6),
    (0x12A0AC, 0x3C014420, 0x3C014456),
)


def apply_guarded_patches(data, patches=WIDE_PATCHES):
    patched = bytearray(data)
    for address, expected, replacement in patches:
        offset = address - 0x120000 + 4096
        if offset < 0 or offset + 4 > len(patched):
            raise ValueError("PAL patch guard is outside the ELF")
        if struct.unpack_from("<I", patched, offset)[0] != expected:
            raise ValueError("PAL patch guard mismatch")
        struct.pack_into("<I", patched, offset, replacement)
    return bytes(patched)


def conf(img, mp, out, rows):
    mp.write_text(
        "Name,Start,End,Size\n"
        + "".join(f"fn_{a:08X},0x{a:08X},0x{b:08X},{b - a}\n" for a, b in rows)
    )
    print(out, validate_map(mp, inspect_elf(img)), flush=True)
    cfg = mp.with_suffix(".toml")
    cfg.write_text(
        "[general]\n"
        + "".join(
            f'{k} = "{relative_to_root(v, P.cwd())}"\n'
            for k, v in [
                ("input", img),
                ("ghidra_output", mp),
                ("output", P("generated") / out),
            ]
        )
        + "single_file_output = false\nlow_memory_mode = true\noutput_worker_threads = 2\npatch_syscalls = false\npatch_cop0 = false\npatch_cache = false\nstubs = []\nskip = []\n"
    )
    with open("work/" + out + ".log", "w") as log:
        subprocess.run(
            executable_command(recompiler_executable(ROOT))
            + [relative_to_root(cfg, P.cwd())],
            stdout=log,
            stderr=subprocess.STDOUT,
            check=True,
        )


_PROBE_FUNCTION = re.compile(r"\bfn_([^\s\"']*?)_")


def probe_addresses(text):
    addresses = set()
    for match in _PROBE_FUNCTION.finditer(text):
        digits = match.group(1)
        if not digits:
            raise ValueError("Malformed probe function address pattern")
        if "(" in digits or ")" in digits:
            group = re.fullmatch(r"([0-9A-Fa-f]*)\(([0-9A-Fa-f|]+)\)", digits)
            if group is None:
                raise ValueError("Malformed probe function address pattern")
            prefix, alternatives = group.groups()
            parts = alternatives.split("|")
            if any(not part for part in parts):
                raise ValueError("Malformed probe function address pattern")
            complete = [prefix + part for part in parts]
        else:
            if not re.fullmatch(r"[0-9A-Fa-f]+", digits):
                raise ValueError("Malformed probe function address pattern")
            complete = [digits]
        for value in complete:
            if len(value) != 8:
                raise ValueError("Malformed probe function address pattern")
            addresses.add(int(value, 16))
    return addresses


def split(b, base, end, off, extra):
    starts = {base, end, *extra}
    for i, (w,) in enumerate(struct.iter_unpack("<I", b[off : off + end - base])):
        pc = base + i * 4
        if w >> 26 == 3:
            d = (pc & 0xF0000000) | ((w & 0x3FFFFFF) * 4)
            if base <= d < end:
                starts.add(d)
        if w >> 16 in (0x27BD, 0x67BD) and w & 0x8000:
            starts.add(pc)
        if w == 0x03E00008 and pc + 8 < end:
            starts.add(pc + 8)
    s = sorted(starts)
    return list(zip(s, s[1:]))


def probe_function_ids(text):
    ids = set()
    for pattern in re.findall(r"(?<![A-Za-z0-9_])fn_00([0-9A-Fa-f|()]+)_", text):
        expanded = [""]
        valid = True
        i = 0
        while i < len(pattern):
            if pattern[i] == "(":
                end = pattern.find(")", i + 1)
                if end < 0:
                    valid = False
                    break
                alternatives = pattern[i + 1 : end].split("|")
                if not all(re.fullmatch(r"[0-9A-Fa-f]+", item) for item in alternatives):
                    valid = False
                    break
                expanded = [prefix + item for prefix in expanded for item in alternatives]
                i = end + 1
            elif pattern[i] in "0123456789abcdefABCDEF":
                j = i
                while j < len(pattern) and pattern[j] in "0123456789abcdefABCDEF":
                    j += 1
                expanded = [prefix + pattern[i:j] for prefix in expanded]
                i = j
            else:
                valid = False
                break
        if valid:
            ids.update(int(item, 16) for item in expanded)
    return ids


def main():
    os.chdir(P(__file__).resolve().parents[1])
    k = P("work/kernel-image-002/kernel.elf")
    rows = []
    for s in inspect_elf(k)["load_segments"]:
        a = s["vaddr"]
        # The final blocks contain the syscall tables, not EE code.
        end = {0x80075000: 0x800752D8, 0x80076000: 0x800766E8}.get(a, a + s["filesz"])
        rows += split(
            k.read_bytes(),
            a,
            end,
            s["offset"],
            [v for v in [0x80075108, 0x800766C0] if a < v < end],
        )
    conf(k, k.parent / "functions-005.csv", "kernel-005", sorted(rows))
    p = P("work/local_input/boot.elf")
    original = p.read_bytes()
    if hashlib.sha256(original).hexdigest() != expected("elf"):
        raise ValueError("Wrong ELF revision")
    b = apply_guarded_patches(original)
    img = P("work/wide.elf")
    img.write_bytes(b)
    extra = {0x120008, 0x2408DC}
    for f in sorted(P("native/runner/cmake").glob("*probe.cmake")):
        text = f.read_text()
        extra.update(probe_addresses(text))
        extra.update(probe_function_ids(text))
    rows = []
    for i in range(struct.unpack_from("<H", b, 48)[0]):
        _, kind, flags, a, off, size = struct.unpack_from(
            "<6I", b, struct.unpack_from("<I", b, 32)[0] + 40 * i
        )
        if (
            kind == 1
            and flags & 4
            and size
            and a >= 0x120000
            and a + size <= 0x120000 + 2251288
        ):
            rows += split(b, a, a + size, off, {x for x in extra if a <= x < a + size})
    if extra - {a for a, b in rows}:
        raise ValueError("Missing required function boundaries")
    conf(img, P("work/functions-rus.csv"), "lift-011", sorted(rows))

    register_entries()


if __name__ == "__main__":
    main()
