#!/usr/bin/env python3
"""Symbolize a sampling profiler histogram.

Usage:
  python scripts/symbolize_profile.py <profile> [options]

Input is the output of native/runner/sampling_profiler.cpp:
  Windows: "<tid> <leaf rva hex> <caller rva hex> <count>"
  Linux:   "<tid> <thread name> <offset hex> <count> [<library>:<symbol>]"

Options:
  --exe PATH          executable to symbolize with (PE image base is added to RVAs;
                      ELF offsets are passed as-is)
  --map PATH          linker map fallback (MSVC map with "Preferred load address" or
                      GNU ld map with Address/Size/Align columns)
  --symbolizer PATH   llvm-symbolizer (default: LLVM_SYMBOLIZER env var or PATH)
  --addr2line PATH    llvm-addr2line fallback (default: PATH)
  --top N             rows per thread (default 25)
  --min-samples N     hide threads with fewer samples (default 1)
  --raw               print raw addresses without symbolizing

If neither --exe nor --map is given, no filesystem lookup happens and raw
addresses are printed. If --map is given without --exe, a sibling <map>.exe is
used when present. Windows PE executables built with clang-mingw carry DWARF
debug info, so llvm-symbolizer (or llvm-addr2line) can resolve addresses inside
the executable directly; a .map only gives function names.

Example:
  DRAKENGARD_PROFILE_SAMPLES=10 DRAKENGARD_PROFILE_SAMPLES_OUT=profile.txt \
      ps2EntryRunner.exe
  python scripts/symbolize_profile.py profile.txt --exe ps2EntryRunner.exe
"""
import bisect
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from collections import Counter, defaultdict


class PeInfo:
    def __init__(self, image_base=0x140000000, image_size=0, is_pe=False, is_elf=False):
        self.image_base = image_base
        self.image_size = image_size
        self.is_pe = is_pe
        self.is_elf = is_elf


def read_pe_info(path):
    try:
        with open(path, "rb") as handle:
            header = handle.read(0x400)
    except OSError:
        return PeInfo()
    if header[:2] == b"MZ" and len(header) >= 0x40:
        try:
            pe_offset = struct.unpack_from("<I", header, 0x3C)[0]
            if header[pe_offset:pe_offset + 4] != b"PE\0\0":
                return PeInfo()
            optional = pe_offset + 24
            magic = struct.unpack_from("<H", header, optional)[0]
            if magic == 0x20B:  # PE32+
                image_base = struct.unpack_from("<Q", header, optional + 24)[0]
            elif magic == 0x10B:  # PE32
                image_base = struct.unpack_from("<I", header, optional + 28)[0]
            else:
                return PeInfo()
            image_size = struct.unpack_from("<I", header, optional + 56)[0]
            return PeInfo(image_base, image_size, is_pe=True)
        except (struct.error, IndexError):
            return PeInfo()
    if header[:4] == b"\x7fELF":
        return PeInfo(0, 0, is_elf=True)
    return PeInfo()


def parse_msvc_map(path):
    syms = []
    base = 0x140000000
    with open(path, errors="replace") as handle:
        for line in handle:
            if "Preferred load address is" in line:
                try:
                    base = int(line.split()[-1], 16)
                except ValueError:
                    pass
                continue
            match = re.match(r"\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s", line)
            if match:
                syms.append((int(match.group(2), 16) - base, match.group(1)))
    return syms, True


def parse_gnu_map(path):
    syms = []
    with open(path, errors="replace") as handle:
        for line in handle:
            parts = line.rstrip("\n").split(None, 3)
            if len(parts) != 4:
                continue
            address, size, align, name = parts
            if not (re.fullmatch(r"[0-9a-fA-F]{8,16}", address) and
                    re.fullmatch(r"[0-9a-fA-F]{8,16}", size) and
                    re.fullmatch(r"[0-9a-fA-F]+", align)):
                continue
            name = name.strip()
            # Skip section lines ("00001000 ... .text") and object/archive
            # input lines ("00001330 ... foo.o:(.text)"). Demangled C++ symbol
            # names may contain '::' and parentheses, so only reject '":("'.
            if not name or name.startswith(".") or ":(" in name:
                continue
            syms.append((int(address, 16), name))
    return syms, False


def load_map(path):
    try:
        with open(path, errors="replace") as handle:
            head = handle.read(4096)
    except OSError:
        return []
    if "Preferred load address" in head or re.search(
            r"^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+\S+\s+[0-9a-fA-F]{16}", head, re.M):
        syms, _ = parse_msvc_map(path)
    else:
        syms, _ = parse_gnu_map(path)
    syms.sort(key=lambda item: item[0])
    return syms


class MapResolver:
    def __init__(self, syms):
        self.syms = syms
        self.addrs = [address for address, _ in syms]

    def resolve(self, rva):
        index = bisect.bisect_right(self.addrs, rva) - 1
        if index < 0:
            return None
        return self.syms[index][1]


class ToolResolver:
    def __init__(self, exe, tool_path, kind, info):
        self.exe = exe
        self.tool = tool_path
        self.kind = kind
        self.info = info
        self.cache = {}

    def to_query_address(self, rva):
        if self.info.is_pe:
            return self.info.image_base + rva
        return rva

    def resolve_many(self, rvas):
        pending = sorted(set(rva for rva in rvas if rva not in self.cache))
        if not pending:
            return
        if self.kind == "symbolizer":
            args = [self.tool, "--obj=" + self.exe, "--functions=linkage",
                    "--no-inlines", "--demangle"]
        else:
            args = [self.tool, "-f", "-C", "-e", self.exe]
        query = "\n".join(f"0x{self.to_query_address(rva):x}" for rva in pending) + "\n"
        try:
            result = subprocess.run(args, input=query, text=True, capture_output=True,
                                    timeout=120)
        except (OSError, subprocess.TimeoutExpired):
            result = None
        lines = []
        if result is not None and result.returncode == 0:
            lines = [line.strip() for line in result.stdout.splitlines() if line.strip()]
        if len(lines) != len(pending) * 2:
            for rva in pending:
                self.cache[rva] = None
            return
        for index, rva in enumerate(pending):
            function = lines[index * 2]
            location = lines[index * 2 + 1]
            if function == "??" or not function:
                self.cache[rva] = None
                continue
            label = function
            if location and not location.startswith("??"):
                # Keep the source location short: basename:line:column.
                path_part = location
                for prefix in (" (discriminator ",):
                    if prefix in path_part:
                        path_part = path_part.split(prefix)[0]
                pieces = path_part.split(":")
                if len(pieces) >= 2:
                    label = f"{function} @ {os.path.basename(pieces[0])}:{pieces[1]}"
                else:
                    label = f"{function} @ {location}"
            self.cache[rva] = label

    def resolve(self, rva):
        if rva not in self.cache:
            self.resolve_many([rva])
        return self.cache.get(rva)


def find_tool(explicit, env_name, names):
    if explicit:
        return explicit if os.path.exists(explicit) else None
    env_value = os.environ.get(env_name)
    if env_value:
        return env_value if os.path.exists(env_value) else None
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


def is_hex(token):
    return bool(re.fullmatch(r"[0-9a-fA-F]+", token))


def parse_profile(path):
    windows = []
    linux = []
    # (tid, kind, leaf, caller, count, outside)
    with open(path, errors="replace") as handle:
        for line_number, raw in enumerate(handle, 1):
            parts = raw.split()
            if not parts:
                continue
            try:
                if len(parts) >= 5:
                    tid = int(parts[0])
                    linux.append((tid, parts[1], int(parts[2], 16), int(parts[3]),
                                  " ".join(parts[4:])))
                elif len(parts) == 4 and is_hex(parts[1]) and is_hex(parts[2]):
                    tid = int(parts[0])
                    windows.append((tid, int(parts[1], 16), int(parts[2], 16), int(parts[3])))
                elif len(parts) == 4:
                    tid = int(parts[0])
                    linux.append((tid, parts[1], int(parts[2], 16), int(parts[3]), ""))
                else:
                    raise ValueError
            except ValueError:
                raise SystemExit(f"{path}:{line_number}: unrecognized profile line: {raw.rstrip()}")
    return windows, linux


def format_percent(count, total):
    return f"{100.0 * count / total:5.1f}%" if total else "  0.0%"


def main(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help"):
        print(__doc__.strip())
        return 0 if len(argv) >= 2 else 2
    profile_path = argv[1]
    exe_path = None
    map_path = None
    symbolizer = None
    addr2line = None
    top = 25
    min_samples = 1
    raw = False
    index = 2
    while index < len(argv):
        arg = argv[index]
        if arg == "--raw":
            raw = True
            index += 1
        elif arg in ("--exe", "--map", "--symbolizer", "--addr2line", "--top", "--min-samples"):
            if index + 1 >= len(argv):
                raise SystemExit(f"{arg} needs a value")
            value = argv[index + 1]
            index += 2
            if arg == "--exe":
                exe_path = value
            elif arg == "--map":
                map_path = value
            elif arg == "--symbolizer":
                symbolizer = value
            elif arg == "--addr2line":
                addr2line = value
            elif arg == "--top":
                top = int(value)
            elif arg == "--min-samples":
                min_samples = int(value)
        else:
            raise SystemExit(f"unknown option: {arg}\n\n{__doc__.strip()}")
    if exe_path is None and map_path:
        candidate = os.path.splitext(map_path)[0] + ".exe"
        if os.path.exists(candidate):
            exe_path = candidate

    info = read_pe_info(exe_path) if exe_path else PeInfo()
    resolver = None
    if not raw and exe_path and os.path.exists(exe_path):
        tool = find_tool(symbolizer, "LLVM_SYMBOLIZER", ["llvm-symbolizer", "llvm-symbolizer.exe"])
        kind = "symbolizer"
        if not tool:
            tool = find_tool(addr2line, "LLVM_ADDR2LINE", ["llvm-addr2line", "llvm-addr2line.exe"])
            kind = "addr2line"
        if tool:
            resolver = ToolResolver(exe_path, tool, kind, info)
    if resolver is None and map_path and os.path.exists(map_path):
        syms = load_map(map_path)
        if syms:
            resolver = MapResolver(syms)

    windows, linux = parse_profile(profile_path)

    def resolve_label(rva):
        if resolver is None:
            return f"0x{rva:x}"
        name = resolver.resolve(rva) if isinstance(resolver, MapResolver) else None
        if isinstance(resolver, ToolResolver):
            name = resolver.resolve(rva)
        return name if name else f"0x{rva:x}"

    per_thread = defaultdict(Counter)
    thread_names = {}
    if windows:
        rvas = set()
        for tid, leaf, caller, count in windows:
            if leaf > 0:
                rvas.add(leaf)
            elif caller > 0:
                rvas.add(caller)
        if isinstance(resolver, ToolResolver):
            resolver.resolve_many(rvas)
        for tid, leaf, caller, count in windows:
            if leaf > 0:
                label = resolve_label(leaf)
            elif caller > 0:
                label = "[blocked] in " + resolve_label(caller)
            else:
                label = "<outside exe>"
            per_thread[tid][label] += count
    if linux:
        rvas = set(offset for _, _, offset, _, _ in linux if offset > 0)
        if isinstance(resolver, ToolResolver):
            resolver.resolve_many(rvas)
        for tid, name, offset, count, outside in linux:
            thread_names[tid] = name
            if offset > 0:
                label = resolve_label(offset)
            elif outside:
                label = outside
            else:
                label = "<outside exe>"
            per_thread[tid][label] += count

    if not per_thread:
        print("no samples")
        return 0
    grand_total = sum(sum(counter.values()) for counter in per_thread.values())
    print(f"total samples: {grand_total} across {len(per_thread)} thread(s)")
    for tid, counter in sorted(per_thread.items(),
                              key=lambda item: -sum(item[1].values())):
        total = sum(counter.values())
        if total < min_samples:
            continue
        header = f"=== thread {tid}: {total} samples"
        if tid in thread_names:
            header += f" ({thread_names[tid]})"
        print(header)
        for label, count in counter.most_common(top):
            print(f"  {format_percent(count, total)}  {count:8d}  {label[:180]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
