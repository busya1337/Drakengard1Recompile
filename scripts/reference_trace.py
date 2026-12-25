"""D1TRC001 binary reference trace reader and deterministic comparator."""
from __future__ import annotations

import hashlib
import json
import struct
from dataclasses import dataclass
from pathlib import Path

HEADER = struct.Struct("<8sII16s")
RECORD = struct.Struct("<IIQQIIIIII")
COUNT_FLAG = 0x80000000
# Keep the module marker below COUNT_FLAG so kind-23 records remain ordinary observations.
RAM_IMPORT_MODULE = 0x00ffffff
KINDS = {
    1: "Checkpoint", 2: "EpochChange", 3: "SessionStart", 4: "SessionEnd",
    5: "FirmwareInitEnter", 6: "FirmwareInitReturn", 7: "EeSifSyscallEnter",
    8: "EeSifSyscallReturn", 9: "IopBootEndRise", 10: "IopRomDataRead",
    11: "IopRom1Read", 12: "IopBootFirstFetch", 13: "IopBootLastFetch",
    14: "IopImportCall", 15: "IopImportPatched", 16: "IopImportUnresolved",
    17: "IopIrqEnter", 18: "EeSifDmaStart", 19: "EeSifDmaComplete",
    20: "EeDmaControl", 21: "EeIntcRaise", 22: "EeIntcAck",
    23: "IopImportStub", 24: "LowRamWordSummary", 25: "LowRamStackSummary",
}
EPOCHS = {0: "passive_setup", 1: "sysmem", 2: "loadcore", 3: "guest_reboot", 4: "runtime"}


@dataclass(frozen=True)
class Trace:
    records: tuple[tuple[int, int, int, int, int, int, int, int, int, int], ...]


def read_trace(path: str | Path) -> Trace:
    data = Path(path).read_bytes()
    if len(data) < HEADER.size:
        raise ValueError("truncated trace header")
    magic, version, record_bytes, _reserved = HEADER.unpack_from(data)
    if magic != b"D1TRC001" or version != 1 or record_bytes != RECORD.size:
        raise ValueError("bad trace header")
    payload = data[HEADER.size:]
    if len(payload) % RECORD.size:
        raise ValueError("trace payload is not a multiple of 48 bytes")
    records = tuple(RECORD.unpack_from(payload, offset)
                    for offset in range(0, len(payload), RECORD.size))
    if any(records[i][2] <= records[i - 1][2] for i in range(1, len(records))):
        raise ValueError("trace sequence is not strictly increasing")
    return Trace(records)


def _digest(rows: list[tuple[int, ...]]) -> str:
    return hashlib.sha256(b"".join(struct.pack("<" + "I" * len(row), *row) for row in rows)).hexdigest()


def _count(mapping: dict, key, amount: int) -> None:
    mapping[key] = mapping.get(key, 0) + amount


def summarize(trace_or_path: Trace | str | Path) -> dict:
    trace = trace_or_path if isinstance(trace_or_path, Trace) else read_trace(trace_or_path)
    totals_observed: dict[str, int] = {}
    totals_count_records: dict[str, int] = {}
    milestones, bootends, epochs, checkpoints, checkpoint_tags, lifecycle = [], [], [], [], [], []
    init_enters, init_returns, firmware_enters, firmware_returns, hle = [], [], [], [], []
    rom_blocks = {10: set(), 11: set()}
    rom_calls = {10: {}, 11: {}}
    imports_static, imports_called, imports_patched = set(), set(), set()
    patched_addresses, imports_by_module = set(), {}
    calls_by_import, patches_by_import = {}, {}
    unresolved = []
    irq_epcs, irq_counts = set(), {}
    dma_start_counts, dma_complete_counts, dma_controls, intc_raise, intc_ack = {}, {}, {}, {}, {}
    words, stack = {}, {"reads": 0, "writes": 0}
    session_start = session_end = dump_complete = False
    session_start_first = bool(trace.records and trace.records[0][0] == 3)
    session_end_last = bool(trace.records and trace.records[-1][0] == 4)
    close_reason = overflow_count = write_errors = 0
    unknown = []

    for kind, epoch, seq, step, a, b, c, d, pc, flags in trace.records:
        name = KINDS.get(kind)
        if name is None:
            unknown.append(kind)
            continue
        is_count = bool(flags & COUNT_FLAG)
        _count(totals_count_records if is_count else totals_observed, name, 1)
        if name == "SessionStart":
            session_start = True
        elif name == "SessionEnd":
            session_end, dump_complete = True, b == 1
            overflow_count, write_errors, close_reason = a, c, d
        elif name == "EpochChange" and not is_count:
            epochs.append(a)
        elif name == "Checkpoint" and not is_count:
            checkpoints.append((a, b))
            checkpoint_tags.append(a)
            if a != 5:
                lifecycle.append(a)
            milestones.append([name, epoch, a, b, c, d, pc])
        elif name in {"FirmwareInitEnter", "FirmwareInitReturn"} and not is_count:
            milestones.append([name, epoch, a, b, c, d, pc])
            if name == "FirmwareInitEnter":
                init_enters.append([epoch, a, b, c, d, pc])
            else:
                init_returns.append([epoch, a, b, c, d, pc])
        elif name == "IopBootEndRise" and not is_count:
            bootends.append([a, epoch, pc])
            milestones.append([name, epoch, a, b, c, d, pc])
        elif name in {"EeSifSyscallEnter", "EeSifSyscallReturn"} and not is_count:
            if flags & 1:
                hle.append([name, epoch, a, b, c, d, pc])
            else:
                (firmware_enters if name.endswith("Enter") else firmware_returns).append(
                    [a, b, c, d, epoch, pc])
                milestones.append([name, epoch, a, b, c, d, pc])
        elif name in {"IopRomDataRead", "IopRom1Read"}:
            rom_blocks[kind].add(a)
            if is_count:
                _count(rom_calls[kind], a, step)
        elif name in {"IopImportCall", "IopImportPatched"}:
            key = (a, b, c)
            base_key = f"{a:x}:{b:x}:{c}"
            if name == "IopImportCall":
                imports_called.add(key)
                if is_count:
                    _count(calls_by_import, base_key, step)
            else:
                imports_patched.add(key)
                patched_addresses.add(d)
                if is_count:
                    _count(patches_by_import, base_key, step)
        elif name == "IopImportStub" and not is_count:
            imports_static.add((a, b, c))
            module = "ram" if flags == RAM_IMPORT_MODULE else str(flags)
            imports_by_module.setdefault(module, []).append([a, b, c])
        elif name == "IopImportUnresolved" and not is_count:
            unresolved.append([pc, a])
        elif name == "IopIrqEnter":
            irq_epcs.add(a)
            if is_count:
                _count(irq_counts, a, step)
        elif name == "EeSifDmaStart":
            _count(dma_start_counts, a, step if is_count else 1)
        elif name == "EeSifDmaComplete":
            _count(dma_complete_counts, a, step if is_count else 1)
        elif name == "EeDmaControl" and is_count:
            _count(dma_controls, f"{a:x}:{b:x}", step)
        elif name == "EeIntcRaise" and is_count:
            _count(intc_raise, a, step)
        elif name == "EeIntcAck" and is_count:
            _count(intc_ack, a, step)
        elif name == "LowRamWordSummary" and not is_count:
            words[a] = {"reads": step, "first_pc": pc, "first_byte": b,
                        "width": c, "rbw": bool(flags & 1)}
        elif name == "LowRamStackSummary":
            stack = {"reads": a, "writes": b}

    word_map = {f"0x{addr:x}": words[addr] for addr in sorted(words)}
    pages = {}
    for addr, data in words.items():
        base = addr & ~0xfff
        page = pages.setdefault(base, {"words_read": 0, "rbw_words": 0, "reads": 0})
        page["words_read"] += 1
        page["rbw_words"] += int(data["rbw"])
        page["reads"] += data["reads"]
    pages = {f"0x{k:x}": pages[k] for k in sorted(pages)}
    highlights = {
        "vectors": _word_range(words, 0, 0x300),
        "sif_code": _word_range(words, 0x5f00, 0x6ba4),
        "syscall_slots": {f"0x{at:x}": {
            "reads": words.get(at, {}).get("reads", 0),
            "rbw": words.get(at, {}).get("rbw", False),
            "first_pc": words.get(at, {}).get("first_pc", 0),
        } for at in (0x1502c, 0x15058, 0x1505c, 0x15060)},
        "stack": stack,
    }
    syscall_numbers = [row[0] for row in firmware_enters]
    command_numbers = [n for n in syscall_numbers if n not in (0x76, 0x100, 0x101)]
    calls_by_number = _counts_by_number(firmware_enters)
    returns_by_number, status_by_number = {}, {}
    for number, _a0, result, _d, _epoch, _pc in firmware_returns:
        key = f"0x{number:x}"
        _count(returns_by_number, key, 1)
        _count(status_by_number.setdefault(key, {}), f"0x{result:x}", 1)
    static_sorted = [list(k) for k in sorted(imports_static)]
    called_sorted = [list(k) for k in sorted(imports_called)]
    patched_sorted = [list(k) for k in sorted(imports_patched)]
    rom_summaries = {
        kind: {"blocks_16b": sorted(rom_blocks[kind]),
               "read_call_count": sum(rom_calls[kind].values()),
               "unique_block_count": len(rom_blocks[kind])}
        for kind in (10, 11)
    }
    dmastat_observed = "0x76" in calls_by_number
    irq_counts_hex = _hex_counts(irq_counts)
    dma_starts = _hex_counts(dma_start_counts)
    dma_completes = _hex_counts(dma_complete_counts)
    return {
        "session_start": session_start, "session_end": session_end,
        "session_start_first": session_start_first, "session_end_last": session_end_last,
        "close_reason": close_reason, "dump_complete": dump_complete,
        "overflow_count": overflow_count, "write_errors": write_errors,
        "incomplete": (not session_start_first or not session_end_last or not session_start or
                       not session_end or not dump_complete or overflow_count > 0 or
                       write_errors > 0 or bool(unknown)),
        "unknown_kinds": sorted(set(unknown)),
        "bootend_count": len(bootends), "bootends": bootends,
        "checkpoint_count": len(checkpoints),
        "max_checkpoint_tag": max((row[0] for row in checkpoints), default=0),
        "last_checkpoint_frame": checkpoints[-1][1] if checkpoints else 0,
        "checkpoint_tags": checkpoint_tags,
        "failure_checkpoint": 6 in checkpoint_tags,
        "lifecycle_checkpoints": lifecycle,
        "epochs": epochs, "milestones": milestones[:512],
        "milestones_count": len(milestones),
        "milestones_sha256": _digest([tuple(int(v) for v in row[1:]) for row in milestones]),
        "firmware_init_enter_count": len(init_enters),
        "firmware_init_return_count": len(init_returns),
        "hle_fallback_syscalls": hle[:512], "hle_fallback_count": len(hle),
        "syscalls": {
            "enter_count": len(firmware_enters),
            "number_sequence_sha256": _digest([(n,) for n in syscall_numbers]),
            "first_256_numbers": syscall_numbers[:256],
            "calls_by_number": calls_by_number,
            "return_count": len(firmware_returns), "returns_by_number": returns_by_number,
            "status_values_by_number": status_by_number,
            "command_numbers": command_numbers,
            "command_sequence_sha256": _digest([(n,) for n in command_numbers]),
            "command_calls_by_number": _counts_by_values(command_numbers),
            "dmastat_observed": dmastat_observed,
        },
        "rom0": rom_summaries[10], "rom1": rom_summaries[11],
        "bootfetch": {
            "first_fetch_count": totals_observed.get("IopBootFirstFetch", 0),
            "last_fetch_count": totals_observed.get("IopBootLastFetch", 0),
            "first": _first_fetch(trace.records),
        },
        "imports": {
            "static_required": static_sorted, "by_module": {
                k: sorted(v) for k, v in sorted(imports_by_module.items())},
            "called_keys": called_sorted, "call_count_by_import": dict(sorted(calls_by_import.items())),
            "patched_keys": patched_sorted, "patched_stub_addresses": sorted(patched_addresses),
            "patch_count_by_import": dict(sorted(patches_by_import.items())),
            "unresolved_count": len(unresolved), "unresolved_first_64": unresolved[:64],
        },
        "irqs": {"counts_by_epc": irq_counts_hex,
                 "irq_vector_epcs": [f"0x{k:x}" for k in sorted(irq_epcs)],
                 "irq_epc_set": [f"0x{k:x}" for k in sorted(irq_epcs)],
                 "irq_total": sum(irq_counts.values())},
        "dma": {
            "starts_by_channel": dma_starts,
            "completes_by_channel": dma_completes,
            "start_counts_by_channel": dma_starts,
            "complete_counts_by_channel": dma_completes,
            "control_counts": dict(sorted(dma_controls.items())),
        },
        "intc": {"raise_counts": _hex_counts(intc_raise), "ack_counts": _hex_counts(intc_ack)},
        "low_ram": {"words": word_map, "pages": pages, "highlight": highlights},
        "totals_observed": dict(sorted(totals_observed.items())),
        "totals_count_records": dict(sorted(totals_count_records.items())),
    }


def _word_range(words: dict[int, dict], start: int, end: int) -> dict:
    selected = [data for addr, data in words.items() if start <= addr < end]
    return {"words_read": len(selected), "rbw_words": sum(bool(item["rbw"]) for item in selected),
            "reads": sum(item["reads"] for item in selected)}


def _counts_by_number(rows: list[list[int]]) -> dict[str, int]:
    return _counts_by_values([row[0] for row in rows])


def _counts_by_values(values: list[int]) -> dict[str, int]:
    result = {}
    for number in values:
        _count(result, f"0x{number:x}", 1)
    return dict(sorted(result.items()))


def _hex_counts(values: dict[int, int]) -> dict[str, int]:
    return {f"0x{k:x}": values[k] for k in sorted(values)}


def _first_fetch(records) -> dict | None:
    for kind, epoch, _seq, step, _a, _b, _c, _d, pc, flags in records:
        if kind == 12 and not flags & COUNT_FLAG:
            return {"epoch": epoch, "pc": pc, "step": step}
    return None


def canonical_json(value: dict) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"))


def _compare_summaries_impl(reference: dict, candidate: dict, expected_bootends: int | None = None) -> dict:
    if expected_bootends is not None and (type(expected_bootends) is not int or expected_bootends not in (1, 2)):
        raise ValueError("expected_bootends must be 1 or 2")
    expected = expected_bootends if expected_bootends is not None else reference["bootend_count"]
    if expected not in (1, 2):
        return {
            "equal": False,
            "checks": {"complete": False, "expected_bootends": False},
            "differences": ["reference did not reach a supported exact BOOTEND count (expected 1 or 2)"],
        }
    ref_slots = reference["low_ram"]["highlight"]["syscall_slots"]
    cand_slots = candidate["low_ram"]["highlight"]["syscall_slots"]
    slot_addresses = sorted(key for key in ref_slots if ref_slots[key]["reads"] > 0)
    candidate_slot_addresses = sorted(key for key in cand_slots if cand_slots[key]["reads"] > 0)
    ref_dma, cand_dma = reference["dma"], candidate["dma"]
    exact_dma_counts = (ref_dma.get("start_counts_by_channel", {}) == cand_dma.get("start_counts_by_channel", {}) and
                        ref_dma.get("complete_counts_by_channel", {}) == cand_dma.get("complete_counts_by_channel", {}))
    ref_calls, cand_calls = reference["syscalls"], candidate["syscalls"]
    command_match = (ref_calls["command_sequence_sha256"] == cand_calls["command_sequence_sha256"] and
                     ref_calls["command_calls_by_number"] == cand_calls["command_calls_by_number"] and
                     ref_calls["dmastat_observed"] == cand_calls["dmastat_observed"] and
                     (expected != 2 or bool(ref_calls["command_numbers"])))
    exact_control_counts = ref_dma["control_counts"] == cand_dma["control_counts"]
    checks = {
        "complete": (not reference["incomplete"] and not candidate["incomplete"] and
                     reference["bootend_count"] > 0 and candidate["bootend_count"] > 0 and
                     reference["session_start_first"] and candidate["session_start_first"] and
                     reference["session_end_last"] and candidate["session_end_last"]),
        "expected_bootends": reference["bootend_count"] == expected and candidate["bootend_count"] == expected,
        "no_failure_checkpoint": (not reference.get("failure_checkpoint", False) and
                                  not candidate.get("failure_checkpoint", False)),
        # BOOTEND #2 is recorded by bus.complete before retiredRebootCompletion changes epoch 3 to 4.
        "bootend_sequence": bool(reference["bootends"]) and bool(candidate["bootends"]) and
                            [(x[0], x[1]) for x in reference["bootends"]] ==
                            [(x[0], x[1]) for x in candidate["bootends"]],
        "lifecycle_checkpoints": bool(reference["lifecycle_checkpoints"]) and
                                 reference["lifecycle_checkpoints"] == candidate["lifecycle_checkpoints"],
        "firmware_init": (reference["firmware_init_enter_count"] >= 1 and
                          candidate["firmware_init_enter_count"] >= 1 and
                          reference["firmware_init_return_count"] == candidate["firmware_init_return_count"] and
                          (expected != 2 or reference["firmware_init_return_count"] >= 1)),
        "command_syscalls": command_match,
        "syscall_slots_read": slot_addresses == candidate_slot_addresses,
        "rom0_blocks": reference["rom0"]["blocks_16b"] == candidate["rom0"]["blocks_16b"],
        "rom1_blocks": reference["rom1"]["blocks_16b"] == candidate["rom1"]["blocks_16b"],
        "imports_called": reference["imports"]["called_keys"] == candidate["imports"]["called_keys"],
        "imports_patched": reference["imports"]["patched_keys"] == candidate["imports"]["patched_keys"],
        "imports_static": reference["imports"]["static_required"] == candidate["imports"]["static_required"],
        "imports_unresolved": reference["imports"]["unresolved_count"] == candidate["imports"]["unresolved_count"] == 0,
        # IRQ PCs vary with scheduling; compare only whether interrupt activity occurred.
        "irq_activity": (reference["irqs"]["irq_total"] > 0) == (candidate["irqs"]["irq_total"] > 0),
        "dma_channels": (set(ref_dma["starts_by_channel"]) == set(cand_dma["starts_by_channel"]) and
                         set(ref_dma["completes_by_channel"]) == set(cand_dma["completes_by_channel"]) and
                         (expected != 2 or (bool(ref_dma["starts_by_channel"]) and
                                            bool(ref_dma["completes_by_channel"])))),
        "dma_control_keys": (set(ref_dma["control_counts"]) == set(cand_dma["control_counts"]) and
                             (expected != 2 or bool(ref_dma["control_counts"]))),
        "unexpected_hle_fallback": reference["hle_fallback_count"] == candidate["hle_fallback_count"],
        "low_ram_pages_read": set(reference["low_ram"]["pages"]) == set(candidate["low_ram"]["pages"]),
    }
    differences = [f"{name} differs" for name, matched in checks.items() if not matched]
    if not checks["expected_bootends"]:
        differences.append(f"expected_bootends: reference={reference['bootend_count']} "
                           f"candidate={candidate['bootend_count']} expected={expected}")
    if not checks["command_syscalls"]:
        differences.append(f"command_syscalls: reference={len(ref_calls['command_numbers'])} "
                           f"candidate={len(cand_calls['command_numbers'])} calls")
    return {"equal": all(checks.values()), "checks": checks, "differences": differences,
             "dma_exact_counts_match": exact_dma_counts,
             "dma_control_exact_counts_match": exact_control_counts}


def compare_summaries(reference: dict, candidate: dict, expected_bootends: int | None = None) -> dict:
    if not isinstance(reference, dict) or not isinstance(candidate, dict):
        raise ValueError("summaries must be JSON objects (dict)")
    try:
        return _compare_summaries_impl(reference, candidate, expected_bootends)
    except (KeyError, TypeError, AttributeError, IndexError) as error:
        raise ValueError(f"malformed summary fields: {error}") from error
