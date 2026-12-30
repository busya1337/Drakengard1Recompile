#!/usr/bin/env python3
"""Exercise the C++ trace writer and validate its exact Python wire format."""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from reference_trace import COUNT_FLAG, KINDS, read_trace, summarize  # noqa: E402


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def clean_env() -> dict[str, str]:
    return {key: value for key, value in os.environ.items() if not key.startswith("DRAKENGARD_")}


def run(executable: str, *args: str) -> None:
    subprocess.run([executable, *args], env=clean_env(), check=True, timeout=30)


def read_status(trace: Path) -> dict:
    return json.loads(Path(str(trace) + ".status.json").read_text())


def main() -> None:
    executable = sys.argv[1]
    run(executable)
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        trace = root / "clean.bin"
        stop = root / "stop"
        run(executable, "write", str(trace), str(stop))
        parsed = read_trace(trace)
        summary = summarize(parsed)
        require(parsed.records[-1][0] == 4, "SessionEnd must be the last record")
        require(summary["session_start_first"] and summary["session_end_last"], "session boundaries")
        require(summary["session_start"] and summary["session_end"] and summary["dump_complete"], "closed dump")
        require(not summary["incomplete"] and summary["close_reason"] == 2, "stop-file close status")
        require(summary["bootend_count"] == 2 and summary["checkpoint_count"] == 2, "write lifecycle events")
        require(summary["rom0"]["blocks_16b"] == [0x20, 0x40], "ROM0 blocks")
        require(summary["rom0"]["read_call_count"] == 3, "ROM0 count aggregation")
        require(summary["rom1"]["blocks_16b"] == [0x10] and summary["rom1"]["read_call_count"] == 1, "ROM1")
        require(summary["imports"]["call_count_by_import"]["11:22:3"] == 2, "import count")
        require(summary["imports"]["static_required"] == [[0x11, 0x22, 3], [0x33, 0x44, 19]],
                "static imports")
        require(summary["imports"]["by_module"]["ram"] == [[0x33, 0x44, 19]], "RAM import module tag")
        require(summary["low_ram"]["words"]["0x16ffc"]["first_pc"] == 0x77770000, "peer TU shares trace state")
        slots = summary["low_ram"]["highlight"]["syscall_slots"]
        require(slots["0x1502c"]["rbw"] and not slots["0x15058"]["rbw"] and
                slots["0x1505c"]["rbw"], "low-RAM read-before-write")
        require(summary["low_ram"]["highlight"]["stack"]["reads"] == 2, "stack summary")
        require(any(row[0] == 14 and row[9] & COUNT_FLAG for row in parsed.records), "count records")
        require(read_status(trace)["closed"] is True, "status sidecar")

        unresolved = root / "unresolved.bin"
        run(executable, "unresolved", str(unresolved))
        require(summarize(unresolved)["imports"]["unresolved_count"] == 1, "unresolved import")

        reboot = root / "reboot-cache.bin"
        run(executable, "reboot_cache", str(reboot))
        reboot_trace = read_trace(reboot)
        reboot_summary = summarize(reboot_trace)
        require(reboot_summary["epochs"] == [1, 2, 3], "reboot cache reset epoch")
        require(reboot_summary["session_end_last"] and not reboot_summary["incomplete"],
                "reboot cache trace is complete")

        cutoff = root / "cutoff.bin"
        run(executable, "bootend_cutoff", str(cutoff))
        cutoff_trace = read_trace(cutoff)
        cutoff_summary = summarize(cutoff_trace)
        require(cutoff_summary["bootend_count"] == 2, "exact bootend cutoff")
        require([edge[0] for edge in cutoff_summary["bootends"]] == [1, 2], "bootend ordinals")
        require(cutoff_summary["close_reason"] == 1 and cutoff_summary["session_end_last"], "cutoff close reason")
        require(cutoff_summary["epochs"] == [1, 3], "epoch transitions are retained before cutoff")
        require(cutoff_trace.records[-1][0] == 4, "no epoch or other record after cutoff SessionEnd")
        require(cutoff_summary["dump_complete"] and not cutoff_summary["incomplete"], "cutoff complete")
        require(read_status(cutoff)["closed"] and not read_status(cutoff)["incomplete"], "cutoff sidecar")

        overflow = root / "overflow.bin"
        run(executable, "overflow", str(overflow))
        overflow_summary = summarize(overflow)
        require(overflow_summary["session_end"] and overflow_summary["dump_complete"], "overflow closed")
        require(overflow_summary["overflow_count"] > 0 and overflow_summary["incomplete"], "overflow incomplete")

        threaded = root / "threaded.bin"
        run(executable, "threaded_close", str(threaded))
        threaded_trace = read_trace(threaded)
        threaded_summary = summarize(threaded_trace)
        require(threaded_summary["session_end_last"] and threaded_trace.records[-1][0] == 4,
                "threaded close ordering")
        require(threaded_summary["dump_complete"] and not threaded_summary["incomplete"],
                "threaded close drain")
        require(read_status(threaded)["closed"] and not read_status(threaded)["incomplete"],
                "threaded close sidecar")
        require(set(KINDS) == set(range(1, 26)), "shared record kind map")


if __name__ == "__main__":
    main()
