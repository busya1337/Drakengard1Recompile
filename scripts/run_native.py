"""Bounded diagnostic native launch for the exact verified Europe ELF."""
from local_fingerprints import expected
from build_paths import executable_command, runner_executable
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from intake import ROOT, fingerprint


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input-complete", action="store_true")
    parser.add_argument("--seconds", type=int, default=20, choices=range(1, 301))
    parser.add_argument("--run", type=int, default=1)
    parser.add_argument("--virtual-pad", action="store_true")
    parser.add_argument("--pad-control", action="store_true")
    parser.add_argument("--gs-metrics", action="store_true")
    card = parser.add_mutually_exclusive_group()
    card.add_argument("--read-only-memory-card", type=Path)
    card.add_argument("--memory-card", type=Path)
    parser.add_argument("--disc", type=Path, default=ROOT / "game/DRAKENGARD_RUS.iso")
    args = parser.parse_args(argv)
    if not args.input_complete:
        parser.error("--input-complete is required")
    if not 1 <= args.run <= 999:
        parser.error("run must be 1..999")
    if args.pad_control and not args.virtual_pad:
        parser.error("Pad control requires --virtual-pad")
    if (args.read_only_memory_card is not None or args.memory_card is not None) and not args.virtual_pad:
        parser.error("Memory card requires --virtual-pad")
    try:
        elf = ROOT / "work/local_input/boot.elf"
        if fingerprint(elf)["sha256"] != expected("elf"):
            raise ValueError("Wrong boot ELF SHA-256")
        disc = args.disc.resolve()
        if not disc.is_file():
            raise ValueError("Missing completed ISO; pass --disc explicitly")
        exe = runner_executable(ROOT)
        executable = fingerprint(exe)
        run = ROOT / "work" / f"native-run-{args.run:03d}"
        run.mkdir(parents=True, exist_ok=False)
        result = {
            "elf_sha256": expected("elf"),
            "disc_expected_sha256": expected("iso"),
            "executable": executable,
            "timeout_seconds": args.seconds,
            "timed_out": False,
            "virtual_pad_experiment": args.virtual_pad,
            "pad_control_experiment": args.pad_control,
            "gs_metrics_experiment": args.gs_metrics,
            "read_only_memory_card": args.read_only_memory_card is not None,
            "writable_memory_card": args.memory_card is not None,
        }
        command = executable_command(exe) + [str(elf), str(disc)]
        environment = os.environ.copy()
        for key in ("DRAKENGARD_VIRTUAL_PAD", "DRAKENGARD_PAD_CONTROL",
                    "DRAKENGARD_GS_METRICS_OUTPUT", "DRAKENGARD_READ_ONLY_MEMORY_CARD",
                    "DRAKENGARD_MEMORY_CARD"):
            environment.pop(key, None)
        if args.read_only_memory_card is not None:
            environment["DRAKENGARD_READ_ONLY_MEMORY_CARD"] = str(args.read_only_memory_card.resolve())
        if args.memory_card is not None:
            environment["DRAKENGARD_MEMORY_CARD"] = str(args.memory_card.resolve())
        if args.gs_metrics:
            environment["DRAKENGARD_GS_METRICS_OUTPUT"] = str(run / "gs-metrics.jsonl")
        if args.pad_control:
            control = run / "pad-control.txt"
            with control.open("x", encoding="ascii", newline="\n") as initial:
                initial.write("D1PAD1 0 FFFF 0\n")
            environment["DRAKENGARD_PAD_CONTROL"] = str(control)
        if args.virtual_pad:
            environment["DRAKENGARD_VIRTUAL_PAD"] = "1"
        with (run / "runtime.log").open("x", encoding="utf-8") as log:
            try:
                child = subprocess.run(command, cwd=elf.parent, stdout=log,
                                       stderr=subprocess.STDOUT, timeout=args.seconds, env=environment)
                result["exit_code"] = child.returncode
            except subprocess.TimeoutExpired:
                result.update({"exit_code": None, "timed_out": True})
        result["disc_verified_by_native"] = "Verified Europe ISO SHA-256" in (run / "runtime.log").read_text(encoding="utf-8", errors="replace")
        (run / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
        print(json.dumps(result, indent=2))
        return 124 if result["timed_out"] else result["exit_code"]
    except (OSError, ValueError) as error:
        print(f"Native launch refused: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
