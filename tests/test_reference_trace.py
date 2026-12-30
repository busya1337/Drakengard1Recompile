import re
import struct
import tempfile
import unittest
import copy
import json
from pathlib import Path

from scripts.reference_trace import (
    COUNT_FLAG, HEADER, KINDS, RAM_IMPORT_MODULE, RECORD, compare_summaries, read_trace, summarize,
)

ROOT = Path(__file__).resolve().parents[1]


def fixture(rows):
    return HEADER.pack(b"D1TRC001", 1, 48, bytes(16)) + b"".join(RECORD.pack(*r) for r in rows)


def valid_rows():
    return [
        (3, 0, 1, 0, 0, 0, 0, 0, 0, 0),
        (2, 1, 2, 0, 1, 0, 0, 0, 0, 0),
        (1, 1, 3, 0, 2, 120, 0, 0, 0, 0),
        (5, 1, 4, 0, 0x80006240, 0, 0, 0, 0, 0),
        (6, 1, 5, 0, 5, 0xfffffffc, 0, 0, 0, 0),
        (7, 1, 6, 0, 0x76, 1, 2, 0, 0x80001000, 0),
        (8, 1, 7, 0, 0x76, 0, 0, 0, 0x80001004, 0),
        (7, 1, 8, 0, 0x77, 1, 2, 0, 0x80001010, 0),
        (9, 1, 9, 7801492, 1, 0, 0, 0, 0xbfc4a000, 0),
        (10, 3, 10, 42, 0x20, 0x21, 4, 0, 0x1000, 0),
        (10, 3, 11, 2, 0x20, 0x21, 4, 0, 0x1000, COUNT_FLAG),
        (10, 3, 12, 1, 0x40, 0x40, 2, 0, 0x1008, COUNT_FLAG),
        (11, 3, 13, 1, 0x10, 0x10, 4, 1, 0x1004, COUNT_FLAG),
        (14, 3, 14, 7, 0x11, 0x22, 3, 0x3000, 0x2000, 0),
        (14, 3, 15, 2, 0x11, 0x22, 3, 0x3000, 0x2000, COUNT_FLAG),
        (14, 4, 16, 5, 0x11, 0x22, 3, 0x3000, 0x2000, COUNT_FLAG),
        (15, 3, 17, 1, 0x11, 0x22, 3, 0x3000, 0x2004, COUNT_FLAG),
        (17, 3, 18, 1, 0x80, 0x400, 0x401, 0, 0x80, COUNT_FLAG),
        (17, 4, 19, 4, 0x80, 0x400, 0x401, 0, 0x80, COUNT_FLAG),
        (18, 3, 20, 0, 0x1000c000, 0x100, 0, 0, 0, 0),
        (19, 3, 21, 0, 0, 0, 0, 0, 0, 0),
        (20, 3, 22, 2, 0x1000f590, 1, 0, 0, 0, COUNT_FLAG),
        (21, 3, 23, 1, 5, 0, 0, 0, 0, COUNT_FLAG),
        (22, 3, 24, 1, 0x20, 0, 0, 0, 0, COUNT_FLAG),
        (23, 1, 25, 0, 0x11, 0x22, 3, 0x10000, 1, 1),
        (24, 1, 26, 5_000_000_000, 0x1502c, 0x1502c, 4, 0, 0x8000, 1),
        (25, 1, 27, 0, 2, 1, 0, 0, 0, 0),
        (1, 3, 28, 1, 5, 320, 0, 0, 0, 0),
        (4, 3, 29, 0, 0, 1, 0, 0, 0, 0),
    ]


class TraceReaderTests(unittest.TestCase):
    def read_rows(self, rows):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "trace.bin"
            path.write_bytes(fixture(rows))
            return summarize(read_trace(path))

    def test_header_truncation_sequence_and_unknown_kind(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.bin"
            path.write_bytes(b"short")
            with self.assertRaises(ValueError):
                read_trace(path)
            path.write_bytes(HEADER.pack(b"WRONG001", 1, 48, bytes(16)))
            with self.assertRaises(ValueError):
                read_trace(path)
            path.write_bytes(fixture([]) + b"x")
            with self.assertRaises(ValueError):
                read_trace(path)
            path.write_bytes(fixture([(3, 0, 2, 0, 0, 0, 0, 0, 0, 0),
                                      (3, 0, 2, 0, 0, 0, 0, 0, 0, 0)]))
            with self.assertRaises(ValueError):
                read_trace(path)
        summary = self.read_rows([(999, 0, 1, 0, 0, 0, 0, 0, 0, 0)])
        self.assertTrue(summary["incomplete"])
        self.assertEqual(summary["unknown_kinds"], [999])

    def test_missing_session_end_is_incomplete_and_count_records_not_milestones(self):
        rows = [row for row in valid_rows() if row[0] != 4]
        rows.append((9, 3, 100, 0, 99, 0, 0, 0, 0, COUNT_FLAG))
        summary = self.read_rows(rows)
        self.assertTrue(summary["incomplete"])
        self.assertFalse(summary["dump_complete"])
        self.assertEqual(summary["bootend_count"], 1)
        self.assertEqual(summary["checkpoint_count"], 2)

    def test_summaries_separate_events_from_count_records(self):
        summary = self.read_rows(valid_rows())
        self.assertFalse(summary["incomplete"])
        self.assertTrue(summary["session_start"] and summary["session_end"])
        self.assertEqual(summary["bootends"], [[1, 1, 0xbfc4a000]])
        self.assertEqual(summary["checkpoint_count"], 2)
        self.assertEqual(summary["checkpoint_tags"], [2, 5])
        self.assertFalse(summary["failure_checkpoint"])
        self.assertEqual(summary["max_checkpoint_tag"], 5)
        self.assertEqual(summary["last_checkpoint_frame"], 320)
        self.assertEqual(summary["epochs"], [1])
        self.assertEqual(summary["firmware_init_enter_count"], 1)
        self.assertEqual(summary["rom0"]["read_call_count"], 3)
        self.assertEqual(summary["rom1"]["read_call_count"], 1)
        self.assertEqual(summary["imports"]["call_count_by_import"]["11:22:3"], 7)
        self.assertEqual(summary["imports"]["static_required"], [[0x11, 0x22, 3]])
        self.assertEqual(summary["imports"]["unresolved_count"], 0)
        self.assertEqual(summary["irqs"]["counts_by_epc"]["0x80"], 5)
        self.assertEqual(summary["irqs"]["irq_total"], 5)
        self.assertEqual(summary["low_ram"]["highlight"]["syscall_slots"]["0x1502c"]["reads"], 5_000_000_000)
        self.assertEqual(summary["low_ram"]["words"]["0x1502c"]["first_byte"], 0x1502c)
        self.assertEqual(summary["low_ram"]["words"]["0x1502c"]["width"], 4)
        self.assertEqual(summary["dma"]["starts_by_channel"], {"0x1000c000": 1})
        self.assertEqual(summary["dma"]["start_counts_by_channel"], {"0x1000c000": 1})
        self.assertEqual(summary["dma"]["completes_by_channel"], {"0x0": 1})
        self.assertEqual(summary["milestones"][-1][0], "Checkpoint")

    def test_comparator_reports_structural_differences(self):
        baseline = self.read_rows(valid_rows())
        self.assertTrue(compare_summaries(baseline, baseline)["equal"])
        for field, key in (("rom0", "blocks_16b"), ("rom1", "blocks_16b")):
            changed = copy.deepcopy(baseline)
            changed[field][key] = []
            check = f"{field}_blocks"
            self.assertFalse(compare_summaries(baseline, changed)["checks"][check])
        for field, key, check in (
            ("imports", "called_keys", "imports_called"),
            ("imports", "patched_keys", "imports_patched"),
            ("imports", "static_required", "imports_static"),
        ):
            changed = copy.deepcopy(baseline)
            changed[field][key] = []
            self.assertFalse(compare_summaries(baseline, changed)["checks"][check])

    def test_comparator_requires_nonempty_dma_for_two_bootends(self):
        baseline = copy.deepcopy(self.read_rows(valid_rows()))
        baseline["bootend_count"] = 2
        baseline["bootends"] = [[1, 1, 0xbfc4a000], [2, 3, 0xbfc4a000]]
        baseline["firmware_init_return_count"] = 1
        self.assertTrue(compare_summaries(baseline, baseline, expected_bootends=2)["equal"])

        for field, check in (
            ("starts_by_channel", "dma_channels"),
            ("completes_by_channel", "dma_channels"),
            ("control_counts", "dma_control_keys"),
        ):
            changed = copy.deepcopy(baseline)
            changed["dma"][field] = {}
            report = compare_summaries(changed, changed, expected_bootends=2)
            self.assertFalse(report["equal"])
            self.assertFalse(report["checks"][check])

        changed = copy.deepcopy(baseline)
        changed["dma"]["starts_by_channel"].pop(next(iter(changed["dma"]["starts_by_channel"])))
        self.assertFalse(compare_summaries(baseline, changed, expected_bootends=2)["equal"])

        one = copy.deepcopy(baseline)
        one["bootend_count"] = 1
        one["bootends"] = one["bootends"][:1]
        for field in ("starts_by_channel", "completes_by_channel", "control_counts"):
            one["dma"][field] = {}
        report = compare_summaries(one, one, expected_bootends=1)
        self.assertTrue(report["checks"]["dma_channels"])
        self.assertTrue(report["checks"]["dma_control_keys"])

    def test_comparator_converts_malformed_summaries_to_value_error(self):
        valid = self.read_rows(valid_rows())
        self.assertTrue(compare_summaries(valid, valid)["equal"])
        for reference, candidate in (
            ({}, {}),
            ([], valid),
            (valid, {**valid, "low_ram": None}),
            ({**valid, "syscalls": {"command_numbers": None}}, valid),
        ):
            with self.subTest(reference=type(reference).__name__, candidate=type(candidate).__name__):
                with self.assertRaises(ValueError):
                    compare_summaries(reference, candidate)
        with self.assertRaises(ValueError):
            compare_summaries(valid, valid, expected_bootends=3)
        with self.assertRaises(ValueError):
            compare_summaries(valid, valid, expected_bootends="2")

    def test_compare_cli_returns_error_for_malformed_summary(self):
        import sys
        sys.path.insert(0, str(ROOT / "scripts"))
        import capture_bios_reference

        valid = self.read_rows(valid_rows())
        with tempfile.TemporaryDirectory() as directory:
            reference = Path(directory) / "reference.json"
            candidate = Path(directory) / "candidate.json"
            reference.write_text("{}")
            candidate.write_text(json.dumps(valid))
            self.assertEqual(capture_bios_reference.main([
                "compare", "--reference", str(reference), "--candidate", str(candidate),
            ]), 2)
    def test_comparator_requires_nonvacuous_lifecycle_and_commands(self):
        empty = self.read_rows([(3, 0, 1, 0, 0, 0, 0, 0, 0, 0),
                                (4, 0, 2, 0, 0, 1, 0, 0, 0, 0)])
        report = compare_summaries(empty, empty)
        self.assertFalse(report["equal"])
        self.assertFalse(report["checks"]["complete"])
        self.assertFalse(report["checks"]["expected_bootends"])
        one = self.read_rows([row for row in valid_rows() if row[0] != 4] +
                             [(4, 3, 29, 0, 0, 1, 0, 0, 0, 0)])
        self.assertTrue(compare_summaries(one, one)["equal"])
        self.assertFalse(compare_summaries(one, one, expected_bootends=2)["checks"]["expected_bootends"])
        no_init = copy.deepcopy(one)
        no_init["firmware_init_enter_count"] = 0
        self.assertFalse(compare_summaries(no_init, no_init)["checks"]["firmware_init"])
        dropped = copy.deepcopy(one)
        dropped["syscalls"]["command_numbers"] = []
        dropped["syscalls"]["command_calls_by_number"] = {}
        dropped["syscalls"]["command_sequence_sha256"] = self.read_rows([]).get("none", "")
        self.assertFalse(compare_summaries(one, dropped)["checks"]["command_syscalls"])
        ordered = copy.deepcopy(one)
        ordered["syscalls"]["command_numbers"] = [0x77, 0x78]
        ordered["syscalls"]["command_calls_by_number"] = {"0x77": 1, "0x78": 1}
        ordered["syscalls"]["command_sequence_sha256"] = "ordered"
        reordered = copy.deepcopy(ordered)
        reordered["syscalls"]["command_numbers"].reverse()
        reordered["syscalls"]["command_sequence_sha256"] = "reordered"
        self.assertFalse(compare_summaries(ordered, reordered)["checks"]["command_syscalls"])

    def test_comparator_ignores_poll_and_periodic_jitter_but_checks_presence(self):
        baseline = self.read_rows(valid_rows())
        changed = copy.deepcopy(baseline)
        changed["syscalls"]["calls_by_number"]["0x76"] = 900
        changed["syscalls"]["status_values_by_number"]["0x76"] = {"0x1": 900}
        changed["checkpoint_count"] += 1
        self.assertTrue(compare_summaries(baseline, changed)["equal"])
        changed["lifecycle_checkpoints"] = [2, 1]
        self.assertFalse(compare_summaries(baseline, changed)["checks"]["lifecycle_checkpoints"])
        changed = copy.deepcopy(baseline)
        changed["dma"]["start_counts_by_channel"]["0x1000c000"] = 900
        changed["dma"]["starts_by_channel"]["0x1000c000"] = 900
        report = compare_summaries(baseline, changed)
        self.assertTrue(report["equal"])
        self.assertFalse(report["dma_exact_counts_match"])
        changed["dma"]["starts_by_channel"] = {}
        changed["dma"]["start_counts_by_channel"] = {}
        self.assertFalse(compare_summaries(baseline, changed)["checks"]["dma_channels"])
        changed = copy.deepcopy(baseline)
        changed["dma"]["control_counts"]["1000f590:1"] = 999
        report = compare_summaries(baseline, changed)
        self.assertTrue(report["equal"])
        self.assertFalse(report["dma_control_exact_counts_match"])
        changed["dma"]["control_counts"]["new:control"] = 1
        self.assertFalse(compare_summaries(baseline, changed)["checks"]["dma_control_keys"])
        changed = copy.deepcopy(baseline)
        slots = changed["low_ram"]["highlight"]["syscall_slots"]
        slots["0x1502c"]["reads"] += 7
        self.assertTrue(compare_summaries(baseline, changed)["equal"])
        slots["0x1502c"]["reads"] = 0
        self.assertFalse(compare_summaries(baseline, changed)["checks"]["syscall_slots_read"])

    def test_session_boundaries_are_strict_and_count_maps_sum(self):
        rows = valid_rows()
        after_end = rows + [(1, 3, 30, 0, 9, 0, 0, 0, 0, 0)]
        after = self.read_rows(after_end)
        self.assertFalse(after["session_end_last"])
        self.assertTrue(after["incomplete"])
        self.assertFalse(compare_summaries(after, after)["checks"]["complete"])
        before_start = [(1, 0, 1, 0, 1, 0, 0, 0, 0, 0)] + [
            tuple([r[0], r[1], r[2] + 1, *r[3:]]) for r in rows]
        before = self.read_rows(before_start)
        self.assertFalse(before["session_start_first"])
        self.assertTrue(before["incomplete"])
        self.assertEqual(before["irqs"]["counts_by_epc"]["0x80"], 5)
        self.assertEqual(before["imports"]["call_count_by_import"]["11:22:3"], 7)

    def test_cpp_contract_and_dmae_trace_address(self):
        header = (ROOT / "native/runner/reference_trace.h").read_text()
        bridge = (ROOT / "native/runner/iop_bridge.cpp").read_text()
        self.assertNotIn("#include <windows.h>", header)
        self.assertIn("traceReadResult(uint32_t address, unsigned width, T value, uint32_t pc)", header)
        self.assertRegex(bridge, r"if\s*\(address\s*==\s*0x1000f590u\)\s*drakengard::trace::emitCounted")
        self.assertNotRegex(bridge, r"if\s*\(address\s*==\s*0x1000f520u\)\s*drakengard::trace::emitCounted")

    def test_cpp_kind_ids_and_header_contract(self):
        header = (ROOT / "native/runner/reference_trace.h").read_text()
        enum_text = header.split("enum class Kind", 1)[1].split("};", 1)[0]
        cpp_kinds = {name: int(number) for name, number in
                     re.findall(r"(\w+)\s*=\s*(\d+)", enum_text)}
        self.assertEqual({value: name for name, value in cpp_kinds.items()}, KINDS)
        self.assertNotIn("#include <windows.h>", header)
        self.assertIn("traceReadResult(uint32_t address, unsigned width, T value, uint32_t pc)", header)

    def test_ram_import_tag_is_not_count_flag(self):
        self.assertFalse(RAM_IMPORT_MODULE & COUNT_FLAG)
        summary = self.read_rows([
            (3, 0, 1, 0, 0, 0, 0, 0, 0, 0),
            (23, 3, 2, 0, 0x33, 0x44, 19, 0x10000, 0x3000, RAM_IMPORT_MODULE),
            (4, 3, 3, 0, 0, 1, 0, 0, 0, 0),
        ])
        self.assertFalse(summary["incomplete"])
        self.assertEqual(summary["imports"]["static_required"], [[0x33, 0x44, 19]])
        self.assertEqual(summary["imports"]["by_module"]["ram"], [[0x33, 0x44, 19]])

    def test_identical_failed_trace_never_compares_equal(self):
        failed = self.read_rows(valid_rows()[:-1] + [
            (1, 3, 29, 0, 6, 0, 0, 0, 0, 0),
            (4, 3, 30, 0, 0, 1, 0, 0, 0, 0),
        ])
        self.assertTrue(failed["failure_checkpoint"])
        report = compare_summaries(failed, failed)
        self.assertFalse(report["equal"])
        self.assertFalse(report["checks"]["no_failure_checkpoint"])

    def test_bootend_one_default_and_zero_reference_gates(self):
        rows = [row for row in valid_rows() if row[0] not in (4, 6, 7, 8)]
        rows.insert(2, (1, 1, 0, 0, 1, 0, 0, 0, 0, 0))
        rows = [tuple([row[0], row[1], index, *row[3:]]) for index, row in enumerate(rows, 1)]
        one = self.read_rows(rows + [(4, 3, len(rows) + 1, 0, 0, 1, 0, 0, 0, 0)])
        self.assertEqual(one["bootend_count"], 1)
        self.assertEqual(one["firmware_init_enter_count"], 1)
        self.assertEqual(one["firmware_init_return_count"], 0)
        self.assertEqual(one["syscalls"]["command_numbers"], [])
        self.assertEqual(one["lifecycle_checkpoints"], [1, 2])
        self.assertTrue(compare_summaries(one, one, expected_bootends=1)["equal"])
        self.assertTrue(compare_summaries(one, one)["equal"])
        dropped_enter = copy.deepcopy(one)
        dropped_enter["firmware_init_enter_count"] = 0
        self.assertFalse(compare_summaries(one, dropped_enter)["checks"]["firmware_init"])
        with self.assertRaises(ValueError):
            compare_summaries(one, one, expected_bootends=3)
        zero = self.read_rows([
            (3, 0, 1, 0, 0, 0, 0, 0, 0, 0),
            (4, 0, 2, 0, 0, 1, 0, 0, 0, 0),
        ])
        self.assertFalse(compare_summaries(zero, zero)["equal"])


if __name__ == "__main__":
    unittest.main()
