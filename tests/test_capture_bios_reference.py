import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import capture_bios_reference as capture


class Fixture(unittest.TestCase):
    BIOS = b"\0" * 4194304

    def make_options(self, root, **overrides):
        root = Path(root)
        paths = {
            "exe": root / "runner.exe", "elf": root / "boot.elf", "iso": root / "game.iso",
            "bundle": root / "bundle.bin", "hardware": root / "hardware.bin",
            "bios": root / "firmware.bin", "mec": root / "mecha.bin", "out_dir": root / "capture",
        }
        paths["exe"].write_bytes(b"synthetic executable")
        paths["elf"].write_bytes(b"\x7fELF" + b"\0" * 60)
        paths["iso"].write_bytes(b"synthetic-iso")
        paths["bundle"].write_bytes(b"D1IOP01\0" + b"\0" * 64)
        paths["hardware"].write_bytes(b"D1HW001\0" + b"\0" * 20)
        paths["bios"].write_bytes(self.BIOS)
        paths["mec"].write_bytes(b"MECH")
        args = ["run"]
        for key, path in paths.items():
            args += ["--" + key.replace("_", "-"), str(path)]
        for key, value in overrides.items():
            flag = "--" + key.replace("_", "-")
            if isinstance(value, bool):
                if value:
                    args.append(flag)
            elif isinstance(value, list):
                for item in value:
                    args += [flag, str(item)]
            else:
                args += [flag, str(value)]
        return capture._parser().parse_args(args), paths

    def fake_deps(self, mode="close", summaries=None, on_spawn=None):
        state = {"now": 0.0, "spawn": 0, "procs": [], "mode": mode}
        summaries = summaries or {}

        class FakeProc:
            pid = 12345
            def __init__(self, path, index):
                self.status = Path(str(path) + ".status.json")
                self.index = index
                self.returncode = None
                self.waited = False
                self.killed = False
                if mode == "early" or (mode == "retry" and index == 1):
                    self.returncode = 1
                elif mode == "early_trace":
                    self.returncode = 1
                    Path(str(self.status).replace(".status.json", "")).write_bytes(b"synthetic trace")
                    self.status.write_text(json.dumps({"closed": False, "bootends": 2,
                                                       "last_checkpoint_frame": 120, "incomplete": False}))
                elif mode in ("firmware5", "early_closed"):
                    self.returncode = 5 if mode == "firmware5" else 1
                    Path(str(self.status).replace(".status.json", "")).write_bytes(b"synthetic trace")
                    self.status.write_text(json.dumps({"closed": True, "bootends": 2,
                                                       "last_checkpoint_frame": 0, "incomplete": False}))
                else:
                    self.status.write_text(json.dumps({"closed": False, "bootends": 0,
                                                       "last_checkpoint_frame": 0, "incomplete": False}))
                state["procs"].append(self)
            def poll(self):
                return self.returncode
            def wait(self, timeout=None):
                self.waited = True
                if mode == "ignore" and not self.killed:
                    raise subprocess.TimeoutExpired("fake-runner", timeout)
                if self.returncode is None:
                    self.returncode = -signal.SIGTERM
                return self.returncode
            def terminate(self):
                self.returncode = -signal.SIGTERM
            def kill(self):
                self.killed = True
                self.returncode = -9

        def popen(command, cwd, env, **kwargs):
            state["spawn"] += 1
            if on_spawn:
                on_spawn(command, cwd, env, state["spawn"])
            return FakeProc(env["DRAKENGARD_BIOS_TRACE"], state["spawn"])

        def sleep(seconds):
            state["now"] += seconds
            proc = state["procs"][-1]
            if proc.returncode is None and mode in ("close", "retry", "iso"):
                if (mode != "retry" or proc.index >= 2) and state["now"] >= 1.2:
                    Path(str(proc.status).replace(".status.json", "")).write_bytes(b"synthetic trace")
                    proc.status.write_text(json.dumps({"closed": True, "bootends": 2,
                                                       "last_checkpoint_frame": 120, "incomplete": False}))

        def run_subprocess(command, **kwargs):
            if command[:2] == ["git", "rev-parse"]:
                return SimpleNamespace(returncode=0, stdout="test-commit\n")
            return SimpleNamespace(returncode=0, stdout="")

        return SimpleNamespace(popen_factory=popen, run_subprocess=run_subprocess,
                               which=lambda name: "/fake/" + name, sleep=sleep,
                               monotonic=lambda: state["now"]), state


class HelperTests(Fixture):
    def test_command_exact_entry_and_init(self):
        values = ["exe", "elf", "iso", "bundle", "sha", "hw", "sha", "bios", "sha", "mec", "sha"]
        command = capture.build_runner_command(*values)
        self.assertEqual(len(command), 12)
        self.assertEqual(command[1:], values[1:] + ["--ee-firmware-entry"])
        self.assertEqual(capture.build_runner_command(*values, firmware_init_only=True)[-1],
                         "--ee-firmware-init")

    def test_copy_verified_and_overwrite_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, dst = root / "a", root / "sub" / "b"
            source.write_bytes(b"synthetic")
            self.assertEqual(capture.copy_verified(source, dst)[1], 9)
            with self.assertRaises(FileExistsError):
                capture.copy_verified(source, dst)
            with self.assertRaises(ValueError):
                capture.copy_verified(root / "absent", root / "missing")

    def test_out_dir_existing_and_ignore_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "repo"
            repo.mkdir()
            with mock.patch.object(capture, "_is_git_ignored", return_value=True):
                capture.validate_out_dir(repo / "ignored", repo)
            with mock.patch.object(capture, "_is_git_ignored", return_value=False):
                with self.assertRaises(ValueError):
                    capture.validate_out_dir(repo / "unignored", repo)
            with mock.patch.object(capture, "_is_git_ignored") as ignored:
                capture.validate_out_dir(root / "outside", repo)
                ignored.assert_not_called()
            existing = root / "existing"
            existing.mkdir()
            with self.assertRaises(ValueError):
                capture.validate_out_dir(existing, repo)

    def test_private_wine_prefix_safety(self):
        with self.assertRaises(ValueError):
            capture.validate_private_wine_prefix(Path.home() / ".wine")
        with tempfile.TemporaryDirectory() as tmp:
            self.assertTrue(capture.validate_private_wine_prefix(Path(tmp) / "prefix").is_absolute())
            existing = Path(tmp) / "existing"
            existing.mkdir()
            with self.assertRaises(ValueError):
                capture.validate_private_wine_prefix(existing)

    def test_trace_name_validation(self):
        for name in ("../x.bin", "..\\x.bin", "C:\\evil.bin", "C:evil.bin", "/abs/x.bin",
                     "sub\\x.bin", "x/y.bin", "NUL.bin", "CON.test.bin", "COM1.bin",
                     ".hidden.bin", "a b.bin", "a.bin:ads", "x.status.json"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                capture.validate_trace_name(name)
        self.assertEqual(capture.validate_trace_name("trace.bin"), "trace.bin")
        self.assertEqual(capture.validate_trace_name("trace-02.bin"), "trace-02.bin")

    def test_wine_cleanup_requires_ownership_marker(self):
        with tempfile.TemporaryDirectory() as tmp:
            prefix = Path(tmp) / "prefix"
            prefix.mkdir()
            deps = SimpleNamespace(which=lambda _: "/fake/wineserver",
                                   run_subprocess=mock.Mock(return_value=SimpleNamespace(returncode=0)))
            env = {"WINEPREFIX": str(prefix)}
            capture._wine_cleanup(deps, env, prefix, Path(tmp))
            deps.run_subprocess.assert_not_called()
            (prefix / ".bios-capture-owned").touch()
            capture._wine_cleanup(deps, env, prefix, Path(tmp))
            self.assertEqual([x.args[0][1] for x in deps.run_subprocess.call_args_list], ["-k", "-w"])

    def test_initial_pad_neutral_and_sequence(self):
        fields = capture._initial_pad_text().split()
        self.assertEqual(fields, ["D1PAD1", "1", "FFFF", "0"])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "pad"
            path.write_text(capture._initial_pad_text())
            capture.send_pad_command(path, 2, 0xfff7, 100)
            self.assertEqual(path.read_text(), "D1PAD1 2 FFF7 100\n")
            capture.send_pad_command(path, 3, 0xbfff, 100)
            self.assertEqual(path.read_text(), "D1PAD1 3 BFFF 100\n")
            capture.send_pad_command(path, 4, 0xbff7, 100)
            self.assertEqual(path.read_text(), "D1PAD1 4 BFF7 100\n")
            with self.assertRaises(ValueError):
                capture.send_pad_command(path, 5, 0xfff7, 0)

    def test_pad_spec_active_low_and_ranges(self):
        self.assertEqual(capture._parse_pad("1.5:start,cross:200"), (1.5, 0xbff7, 200))
        with self.assertRaises(ValueError):
            capture._parse_pad("1:cross:0")
        with self.assertRaises(ValueError):
            capture._parse_pad("3601:none:1")

    def test_extra_env_validation_pure(self):
        self.assertEqual(capture.parse_extra_env(["DRAKENGARD_FOO=1"]), {"DRAKENGARD_FOO": "1"})
        for item in ["HOME=/x", "DRAKENGARD_BAD!X=1", "DRAKENGARD_FOO=", "DRAKENGARD_FOO"]:
            with self.subTest(item=item), self.assertRaises(ValueError):
                capture.parse_extra_env([item])
        for key in capture.RESERVED:
            with self.subTest(key=key), self.assertRaises(ValueError):
                capture.parse_extra_env([key + "=x"])
        self.assertEqual(capture.parse_extra_env(["drakengard_cpu_gs_worker=0"]),
                         {"DRAKENGARD_CPU_GS_WORKER": "0"})
        for item in ("drakengard_memory_card=/evil", "drAkEnGaRd_BIOS_TRACE=/evil"):
            with self.subTest(item=item), self.assertRaises(ValueError):
                capture.parse_extra_env([item])

    def test_case_insensitive_environment_isolation(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, wine=True)
            captured = {}
            deps, _ = self.fake_deps(on_spawn=lambda command, cwd, env, index: captured.update(env))
            with mock.patch.dict(os.environ, {
                    "drakengard_bios_trace": "/evil1",
                    "DrAkEnGaRd_Memory_Card": "C:\\evil",
                    "wineprefix": "/evil/prefix", "WINEDEBUG": "err+all"}):
                with mock.patch("os.killpg", create=True):
                    capture.run_capture(options, deps)
            self.assertEqual(captured["DRAKENGARD_BIOS_TRACE"],
                             str((Path(tmp) / "capture" / "attempt-1" / "trace.bin").resolve()))
            self.assertNotIn("drakengard_bios_trace", captured)
            self.assertNotIn("DrAkEnGaRd_Memory_Card", captured)
            self.assertNotIn("wineprefix", captured)
            self.assertEqual(captured["WINEPREFIX"], str((Path(tmp) / "capture" / "wine-prefix").resolve()))
            self.assertEqual(captured["WINEDEBUG"], "-all")
            self.assertNotIn("DRAKENGARD_MEMORY_CARD", captured)

    def test_wine_default_prefix_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, wine_prefix=Path.home() / ".wine")
            deps, _ = self.fake_deps()
            with mock.patch("os.killpg", create=True), self.assertRaises(ValueError):
                capture.run_capture(options, deps)
            self.assertFalse(paths["out_dir"].exists())

    def test_existing_wine_prefix_rejected_before_runner_or_wineboot(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True)
            prefix = Path(tmp) / "existing-prefix"
            prefix.mkdir()
            options.wine_prefix = prefix
            deps, _ = self.fake_deps()
            deps.run_subprocess = mock.Mock()
            with self.assertRaises(ValueError):
                capture.run_capture(options, deps)
            self.assertFalse(paths["out_dir"].exists())
            deps.run_subprocess.assert_not_called()
            with self.assertRaises(ValueError):
                capture.validate_private_wine_prefix(Path("relative-prefix"))

    def test_summarize_refuses_existing_json(self):
        with tempfile.TemporaryDirectory() as tmp:
            trace, target = Path(tmp) / "trace", Path(tmp) / "summary.json"
            trace.write_bytes(b"x")
            target.write_text("{}")
            with mock.patch.object(capture, "_summarize_trace", return_value={}):
                self.assertEqual(capture.main(["summarize", "--trace", str(trace), "--json", str(target)]), 2)

    def test_compare_exit_codes_and_write(self):
        with tempfile.TemporaryDirectory() as tmp:
            a, b, out = (Path(tmp) / name for name in ("a.json", "b.json", "out.json"))
            a.write_text("{}")
            b.write_text("{}")
            with mock.patch.object(capture, "_compare_summaries", return_value={"equal": True, "differences": []}):
                self.assertEqual(capture.main(["compare", "--reference", str(a), "--candidate", str(b)]), 0)
            with mock.patch.object(capture, "_compare_summaries", return_value={"equal": False, "differences": ["d"]}):
                self.assertEqual(capture.main(["compare", "--reference", str(a), "--candidate", str(b),
                                               "--json", str(out)]), 1)
            self.assertTrue(out.exists())

    def test_compare_cli_value_error_returns_2(self):
        with tempfile.TemporaryDirectory() as tmp:
            reference, candidate = Path(tmp) / "reference.json", Path(tmp) / "candidate.json"
            reference.write_text("{}")
            candidate.write_text("{}")
            with mock.patch.object(capture, "_compare_summaries",
                                   side_effect=ValueError("malformed summary fields: 'x'")):
                self.assertEqual(capture.main(["compare", "--reference", str(reference),
                                               "--candidate", str(candidate)]), 2)


class LifecycleTests(Fixture):
    def test_preflight_bad_inputs_leave_no_out_dir(self):
        cases = [
            ("bios", b"short"), ("mec", b"x"), ("hardware", b"x"),
            ("bundle", b"badmagic" + b"x" * 20), ("elf", b"notelf"),
        ]
        for role, data in cases:
            with self.subTest(role=role), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp)
                paths[role].write_bytes(data)
                with self.assertRaises(ValueError):
                    capture.run_capture(options, self.fake_deps()[0])
                self.assertFalse(paths["out_dir"].exists())

    def test_preflight_bad_bundle_size_missing_input_and_rom1(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp)
            paths["bundle"].write_bytes(b"D1IOP01\0" + b"x" * (512 * 1024))
            with self.assertRaises(ValueError):
                capture.run_capture(options)
            self.assertFalse(paths["out_dir"].exists())
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp)
            paths["exe"].unlink()
            with self.assertRaises(ValueError):
                capture.run_capture(options)
            self.assertFalse(paths["out_dir"].exists())
        for companion_kind in ("append", "replace"):
            with tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp)
                companion = (Path(str(paths["bios"]) + ".rom1") if companion_kind == "append"
                             else paths["bios"].with_suffix(".rom1"))
                companion.write_bytes(b"")
                with self.assertRaises(ValueError):
                    capture.run_capture(options)
                self.assertTrue(companion.exists())
                self.assertFalse(paths["out_dir"].exists())

    def test_preflight_numeric_and_extra_validation(self):
        cases = [{"seconds": 0}, {"close_timeout": 121}, {"wineboot_timeout": 4}, {"retries": 6},
                 {"min_bootends": 3}, {"stop_after_bootends": 0}, {"stop_after_frames": 0},
                 {"trace_name": "../trace.bin"}, {"read_only_card": True}, {"extra_env": ["HOME=x"]}]
        for override in cases:
            with self.subTest(override=override), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp, **override)
                with self.assertRaises(ValueError):
                    capture.run_capture(options, self.fake_deps()[0])
                self.assertFalse(paths["out_dir"].exists())

    def test_trace_name_bad_paths_fail_before_output_creation(self):
        names = ("../x.bin", "..\\x.bin", "C:\\evil.bin", "C:evil.bin", "/abs/x.bin",
                 "sub\\x.bin", "x/y.bin", "NUL.bin", "CON.test.bin", "COM1.bin",
                 ".hidden.bin", "a b.bin", "a.bin:ads", "x.status.json")
        for name in names:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp, trace_name=name)
                with self.assertRaises(ValueError):
                    capture.run_capture(options, self.fake_deps()[0])
                self.assertFalse(paths["out_dir"].exists())

    def test_stop_after_bootends_validation(self):
        for count in (0, 3, -1):
            with self.subTest(count=count), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp, stop_after_bootends=count)
                with self.assertRaises(ValueError):
                    capture.run_capture(options, self.fake_deps()[0])
                self.assertFalse(paths["out_dir"].exists())

    def test_conflicting_cutoff_options_rejected(self):
        cases = ({"stop_after_bootends": 2, "stop_after_frames": 120},
                 {"firmware_init_only": True, "stop_after_bootends": 2},
                 {"firmware_init_only": True, "stop_after_frames": 120})
        for override in cases:
            with self.subTest(override=override), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp, **override)
                with self.assertRaises(ValueError):
                    capture.run_capture(options, self.fake_deps()[0])
                self.assertFalse(paths["out_dir"].exists())

    def test_bootend_mode_requires_not_early_exit(self):
        summary = {"session_start": True, "session_end": True, "dump_complete": True,
                   "incomplete": False, "bootend_count": 2, "close_reason": 1}
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, stop_after_bootends=2, min_bootends=1)
            deps, _ = self.fake_deps(mode="early_trace")
            statuses = iter(({"closed": False}, {"closed": False},
                             {"closed": True, "incomplete": False}))
            with mock.patch.object(capture, "_summarize_trace", return_value=summary), \
                    mock.patch.object(capture, "_read_status", side_effect=lambda _: next(statuses)):
                args = ["run"]
                for key in ("exe", "elf", "iso", "bundle", "hardware", "bios", "mec", "out_dir"):
                    args += ["--" + key.replace("_", "-"), str(getattr(options, key))]
                args += ["--stop-after-bootends", "2", "--min-bootends", "1"]
                self.assertEqual(capture.main(args, deps=deps), 2)
            manifest = json.loads((paths["out_dir"] / "manifest.json").read_text())
            self.assertFalse(manifest["capture_ok"])
            self.assertEqual(manifest["stop_reason"], "process_exited")
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, stop_after_bootends=2, min_bootends=1)
            deps, _ = self.fake_deps(mode="early_closed")
            with mock.patch.object(capture, "_summarize_trace", return_value=summary):
                result = capture.run_capture(options, deps)
            self.assertTrue(result["capture_ok"])
            self.assertEqual(result["stop_reason"], "bootends")

    def test_failure_checkpoint_timeout_close_rejected(self):
        summary = {"session_start": True, "session_end": True, "dump_complete": True,
                   "incomplete": False, "bootend_count": 1, "close_reason": 2,
                   "last_checkpoint_frame": 120, "failure_checkpoint": True}
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, stop_after_frames=120, min_bootends=1)
            args = ["run"]
            for key in ("exe", "elf", "iso", "bundle", "hardware", "bios", "mec", "out_dir"):
                args += ["--" + key.replace("_", "-"), str(paths[key])]
            args += ["--stop-after-frames", "120"]
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                                                            return_value=summary):
                self.assertEqual(capture.main(args, deps=self.fake_deps()[0]), 2)
            attempt = json.loads((paths["out_dir"] / "attempt-1" / "manifest.json").read_text())
            overall = json.loads((paths["out_dir"] / "manifest.json").read_text())
            self.assertFalse(attempt["capture_ok"])
            self.assertTrue(attempt["failure_checkpoint"])
            self.assertFalse(overall["capture_ok"])
            self.assertIsNone(overall["successful_attempt"])
            self.assertTrue(overall["attempt_results"][0]["failure_checkpoint"])

    def test_failure_checkpoint_attempt_not_selected_retry_succeeds(self):
        failed_summary = {"session_start": True, "session_end": True, "dump_complete": True,
                          "incomplete": False, "bootend_count": 1, "close_reason": 2,
                          "last_checkpoint_frame": 120, "failure_checkpoint": True}
        successful_summary = {**failed_summary, "failure_checkpoint": False}
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, stop_after_frames=120, retries=2)
            args = ["run"]
            for key in ("exe", "elf", "iso", "bundle", "hardware", "bios", "mec", "out_dir"):
                args += ["--" + key.replace("_", "-"), str(paths[key])]
            args += ["--stop-after-frames", "120", "--retries", "2"]
            with mock.patch("os.killpg", create=True), mock.patch.object(
                    capture, "_summarize_trace", side_effect=[failed_summary, successful_summary]):
                self.assertEqual(capture.main(args, deps=self.fake_deps()[0]), 0)
            attempt1 = json.loads((paths["out_dir"] / "attempt-1" / "manifest.json").read_text())
            overall = json.loads((paths["out_dir"] / "manifest.json").read_text())
            self.assertFalse(attempt1["capture_ok"])
            self.assertTrue(attempt1["failure_checkpoint"])
            self.assertTrue(overall["capture_ok"])
            self.assertEqual(overall["successful_attempt"], 2)
            self.assertEqual([x["failure_checkpoint"] for x in overall["attempt_results"]], [True, False])

    def test_exact_bootend_cutoff_is_required(self):
        for count, close_reason, expected in ((1, 1, False), (2, 2, False), (2, 1, True)):
            with self.subTest(count=count, close_reason=close_reason), tempfile.TemporaryDirectory() as tmp:
                options, _ = self.make_options(tmp, stop_after_bootends=2, min_bootends=1)
                deps, _ = self.fake_deps()
                summary = {"session_start": True, "session_end": True, "dump_complete": True,
                           "incomplete": False, "bootend_count": count, "close_reason": close_reason}
                with mock.patch.object(capture, "_summarize_trace", return_value=summary):
                    result = capture.run_capture(options, deps)
                self.assertEqual(result["capture_ok"], expected)
                self.assertEqual(result["cutoff_exact"], expected)
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, stop_after_bootends=2)
            deps, _ = self.fake_deps(mode="early")
            result = capture.run_capture(options, deps)
            self.assertEqual(result["stop_reason"], "process_exited")
            self.assertFalse(result["capture_ok"])

    def test_frame_timeout_and_firmware_cutoffs(self):
        good = {"session_start": True, "session_end": True, "dump_complete": True,
                "incomplete": False, "bootend_count": 1, "close_reason": 2,
                "last_checkpoint_frame": 120}
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, stop_after_frames=120)
            with mock.patch.object(capture, "_summarize_trace", return_value=good):
                self.assertTrue(capture.run_capture(options, self.fake_deps()[0])["capture_ok"])
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, seconds=1)
            with mock.patch.object(capture, "_summarize_trace", return_value=good):
                self.assertTrue(capture.run_capture(options, self.fake_deps()[0])["capture_ok"])
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, seconds=60)
            result = capture.run_capture(options, self.fake_deps(mode="early")[0])
            self.assertEqual(result["stop_reason"], "process_exited")
            self.assertFalse(result["capture_ok"])
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, stop_after_frames=120)
            summary = {**good, "last_checkpoint_frame": 0, "close_reason": 0}
            with mock.patch.object(capture, "_summarize_trace", return_value=summary):
                result = capture.run_capture(options, self.fake_deps(mode="early_closed")[0])
            self.assertFalse(result["capture_ok"])
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp, firmware_init_only=True)
            summary = {**good, "firmware_init_return_count": 1}
            with mock.patch.object(capture, "_summarize_trace", return_value=summary):
                result = capture.run_capture(options, self.fake_deps(mode="firmware5")[0])
            self.assertTrue(result["capture_ok"])
        with tempfile.TemporaryDirectory() as tmp:
            options, _ = self.make_options(tmp)
            with mock.patch.object(capture, "_summarize_trace", return_value={**good, "close_reason": 0}):
                result = capture.run_capture(options, self.fake_deps(mode="firmware5")[0])
            self.assertFalse(result["capture_ok"])

    def test_happy_path_bootend_cutoff_and_wine_scope(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, stop_after_bootends=2, min_bootends=2)
            captured, commands = {}, []
            def inspect(command, cwd, env, index):
                captured.update(command=command, cwd=cwd, env=dict(env))
            deps, state = self.fake_deps(on_spawn=inspect)
            run_subprocess = deps.run_subprocess
            def record(command, **kwargs):
                commands.append((command, kwargs.get("env", {})))
                return run_subprocess(command, **kwargs)
            deps.run_subprocess = record
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 2, "close_reason": 1}):
                result = capture.run_capture(options, deps)
            self.assertTrue(result["capture_ok"])
            self.assertEqual(result["successful_attempt"], 1)
            self.assertTrue((paths["out_dir"] / "summary.json").exists())
            self.assertEqual(result["hardware_gpu_verified"], False)
            self.assertEqual(state["spawn"], 1)
            self.assertTrue((paths["out_dir"] / "attempt-1" / "manifest.json").exists())
            self.assertEqual(captured["cwd"], str((paths["out_dir"] / "attempt-1").resolve()))
            self.assertEqual(captured["command"][0], "/fake/wine")
            self.assertEqual(len(captured["command"][1:]), 12)
            self.assertEqual(captured["command"][-1], "--ee-firmware-entry")
            self.assertEqual(captured["env"]["DRAKENGARD_BIOS_TRACE_STOP_AFTER_BOOTENDS"], "2")
            wineboot = [c for c, _ in commands if "wineboot" in c]
            self.assertEqual(len(wineboot), 1)
            for command, command_env in commands:
                if "wineserver" in command[0]:
                    self.assertEqual(command_env["WINEPREFIX"], captured["env"]["WINEPREFIX"])
                    self.assertNotEqual(command_env["WINEPREFIX"], str(Path.home() / ".wine"))

    def test_env_hygiene_and_safe_defaults(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, extra_env=["DRAKENGARD_CPU_GS_WORKER=0"])
            captured = {}
            def inspect(command, cwd, env, index):
                captured.update(env)
            deps, _ = self.fake_deps(on_spawn=inspect)
            with mock.patch.dict(os.environ, {"DRAKENGARD_RENDERER": "cpu",
                    "DRAKENGARD_EE_RAM_OUTPUT": "/tmp/x", "DRAKENGARD_MEMORY_CARD": "/bad",
                    "DRAKENGARD_BIOS_TRACE": "/bad", "SECRET_TOKEN": "secret"}), \
                 mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                capture.run_capture(options, deps)
            for key in ("DRAKENGARD_RENDERER", "DRAKENGARD_EE_RAM_OUTPUT", "DRAKENGARD_MEMORY_CARD"):
                self.assertNotIn(key, captured)
            self.assertEqual(captured["DRAKENGARD_INTERNAL_SCALE"], "1")
            self.assertEqual(captured["DRAKENGARD_CPU_GS_WORKER"], "0")
            self.assertEqual(captured["DRAKENGARD_GS_DIRECT_TINY"], "1")
            self.assertIn("mscoree=d", captured["WINEDLLOVERRIDES"])
            manifest = json.loads((paths["out_dir"] / "manifest.json").read_text())
            self.assertNotIn("SECRET_TOKEN", manifest["environment"])

    def test_card_copy_isolated_and_readonly_environment(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            options, paths = self.make_options(root, wine=True)
            card = root / "card.ps2"
            card.write_bytes(b"A" * 8650752)
            options.card = card
            seen = {}
            deps, _ = self.fake_deps(on_spawn=lambda c, cwd, env, n: seen.update(env))
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                capture.run_capture(options, deps)
            self.assertEqual(card.read_bytes()[:1], b"A")
            self.assertTrue(Path(seen["DRAKENGARD_MEMORY_CARD"]).is_file())
            self.assertNotIn("DRAKENGARD_READ_ONLY_MEMORY_CARD", seen)

    def test_readonly_card_sets_only_readonly_variable(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp)
            card = Path(tmp) / "card.ps2"
            card.write_bytes(b"R" * 8650752)
            options.card, options.read_only_card = card, True
            seen = {}
            deps, _ = self.fake_deps(on_spawn=lambda command, cwd, env, n: seen.update(env))
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                capture.run_capture(options, deps)
            self.assertIn("DRAKENGARD_READ_ONLY_MEMORY_CARD", seen)
            self.assertNotIn("DRAKENGARD_MEMORY_CARD", seen)

    def test_pad_schedule_is_monotonic_and_cutoff_stops_sends(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, pad_at=["0.4:start:200", "0.8:cross:100"])
            deps, _ = self.fake_deps()
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                capture.run_capture(options, deps)
            attempt = paths["out_dir"] / "attempt-1"
            events = [json.loads(x) for x in (attempt / "pad-events.jsonl").read_text().splitlines()]
            self.assertEqual([x["sequence"] for x in events], [2, 3])
            self.assertEqual([x["buttons"] for x in events], ["FFF7", "BFFF"])
            self.assertEqual((attempt / "pad-control.txt").read_text(), "D1PAD1 3 BFFF 100\n")

    def test_close_timeout_escalates_and_writes_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, seconds=1, close_timeout=1)
            deps, state = self.fake_deps(mode="ignore")
            with mock.patch("os.killpg", create=True) as killpg, mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": False, "dump_complete": False,
                                  "incomplete": True, "bootend_count": 0}):
                result = capture.run_capture(options, deps)
            self.assertFalse(result["capture_ok"])
            attempt = json.loads((paths["out_dir"] / "attempt-1" / "manifest.json").read_text())
            self.assertTrue(attempt["close_timed_out"])
            if os.name == "nt":
                self.assertTrue(state["procs"][0].killed)
            else:
                self.assertIn(signal.SIGKILL, [call.args[1] for call in killpg.call_args_list])

    def test_early_exit_is_fast(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, seconds=1000)
            deps, state = self.fake_deps(mode="early")
            with mock.patch("os.killpg", create=True):
                result = capture.run_capture(options, deps)
            self.assertEqual(result["stop_reason"], "process_exited")
            self.assertFalse(result["timed_out"])
            self.assertLess(state["now"], 1000)
            self.assertTrue((paths["out_dir"] / "manifest.json").exists())

    def test_incomplete_trace_and_low_bootends_fail(self):
        for summary, minimum in [
            ({"session_start": True, "session_end": True, "dump_complete": True, "incomplete": True,
              "bootend_count": 2}, 1),
            ({"session_start": True, "session_end": False, "dump_complete": False, "incomplete": False,
              "bootend_count": 1}, 2),
        ]:
            with self.subTest(summary=summary), tempfile.TemporaryDirectory() as tmp:
                options, paths = self.make_options(tmp, wine=True, min_bootends=minimum)
                deps, _ = self.fake_deps()
                with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace", return_value=summary):
                    result = capture.run_capture(options, deps)
                self.assertFalse(result["capture_ok"])
                self.assertTrue((paths["out_dir"] / "attempt-1" / "manifest.json").exists())

    def test_retries_second_attempt_succeeds_and_wineboot_once(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, retries=3)
            deps, state = self.fake_deps(mode="retry")
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 2, "close_reason": 2}):
                result = capture.run_capture(options, deps)
            self.assertTrue(result["capture_ok"])
            self.assertEqual(result["successful_attempt"], 2)
            self.assertEqual(result["attempt_count"], 2)
            self.assertTrue((paths["out_dir"] / "attempt-1" / "manifest.json").exists())
            self.assertTrue((paths["out_dir"] / "attempt-2" / "manifest.json").exists())

    def test_all_retries_fail_preserve_manifests(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True, retries=2)
            deps, _ = self.fake_deps(mode="early")
            with mock.patch("os.killpg", create=True):
                result = capture.run_capture(options, deps)
            self.assertFalse(result["capture_ok"])
            self.assertIsNone(result["successful_attempt"])
            self.assertEqual(result["attempt_count"], 2)
            self.assertTrue(all((paths["out_dir"] / f"attempt-{n}" / "manifest.json").exists() for n in (1, 2)))

    def test_wineboot_failure_manifest_and_scoped_cleanup(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True)
            commands = []
            def run(command, **kw):
                commands.append((command, kw.get("env", {})))
                return SimpleNamespace(returncode=1 if "wineboot" in command else 0, stdout="")
            deps, _ = self.fake_deps()
            deps.run_subprocess = run
            with mock.patch("os.killpg", create=True):
                result = capture.run_capture(options, deps)
            self.assertFalse(result["capture_ok"])
            self.assertEqual(result["stage"], "wineboot")
            wineboot = next(command for command, _ in commands if "wineboot" in command)
            self.assertEqual(wineboot[1:], ["wineboot", "-u"])
            self.assertTrue(all(x[1].get("WINEPREFIX") != str(Path.home() / ".wine") for x in commands))
            self.assertTrue((paths["out_dir"] / "manifest.json").exists())

    def test_iso_mtime_change_detected(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp, wine=True)
            deps, state = self.fake_deps()
            original_sleep = deps.sleep
            def mutate(seconds):
                original_sleep(seconds)
                stat = paths["iso"].stat()
                os.utime(paths["iso"], ns=(stat.st_atime_ns, stat.st_mtime_ns + 1_000_000_000))
            deps.sleep = mutate
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                result = capture.run_capture(options, deps)
            self.assertFalse(result["iso_unchanged"])
            self.assertFalse(result["capture_ok"])

    def test_main_run_exit_status(self):
        with tempfile.TemporaryDirectory() as tmp:
            options, paths = self.make_options(tmp)
            argv = ["run"]
            for key in ("exe", "elf", "iso", "bundle", "hardware", "bios", "mec", "out_dir"):
                argv += ["--" + key.replace("_", "-"), str(paths[key])]
            deps, _ = self.fake_deps()
            with mock.patch("os.killpg", create=True), mock.patch.object(capture, "_summarize_trace",
                    return_value={"session_start": True, "session_end": True, "dump_complete": True,
                                  "incomplete": False, "bootend_count": 1, "close_reason": 2}):
                self.assertEqual(capture.main(argv, deps=deps), 0)
            failed = {"capture_ok": False, "stop_reason": "process_exited", "bootend_count": 0,
                      "trace_closed_cleanly": False, "iso_unchanged": True, "successful_attempt": None}
            with mock.patch.object(capture, "run_capture", return_value=failed):
                self.assertEqual(capture.main(argv), 2)


class TraceMacroCMakeContractTests(unittest.TestCase):
    def test_combined_header_integration_and_pinned_anchors(self):
        root = Path(__file__).resolve().parents[1]
        hooks = (root / "native/runner/cmake/trace_hooks.cmake").read_text(encoding="utf-8")
        writer = (root / "native/runner/cmake/write_watch.cmake").read_text(encoding="utf-8")
        self.assertIn("include_guard(GLOBAL)", hooks)
        self.assertNotIn("private_trace_include", hooks)
        self.assertNotIn("drakengard_write_trace_wrapper", hooks)
        self.assertIn("function(drakengard_generate_write_watch_header", writer)
        self.assertIn("drakengard_instrument_trace_macros(write_watch_source)", writer)
        self.assertIn("file(CONFIGURE OUTPUT", writer)
        self.assertNotIn("file(WRITE", writer)
        self.assertIn("if(TARGET ps2EntryRunner)", writer)
        pinned = root / "tools/ps2recomp/ps2xRuntime/include/ps2_runtime_macros.h"
        if not pinned.is_file():
            self.skipTest("local pinned PS2Recomp checkout is unavailable")
        text = pinned.read_text(encoding="utf-8")
        for width in (1, 2, 4, 8, 16):
            bits = width * 8
            self.assertEqual(text.count(f": FAST_READ{bits}(_addr);"), 1)
            write = (f"FAST_WRITE{bits}(_addr, _value);" if width == 16 else
                     f"FAST_WRITE{bits}(_addr, (val));")
            self.assertEqual(text.count(write), 1)


if __name__ == "__main__":
    unittest.main()
