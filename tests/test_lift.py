"""Synthetic validation for the exact-input lift guard, without installed toolchain."""
import contextlib
import io
import sys
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import lift
import run_native
from intake import inspect_elf
from make_smoke_fixture import elf_bytes


class LiftTests(unittest.TestCase):
    def test_smoke_fixture_is_valid_executable(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "return42.elf"
            path.write_bytes(elf_bytes())
            info = inspect_elf(path)
            self.assertEqual(info["entry"], 0x1000)
            self.assertEqual(info["load_segments"][0]["filesz"], 12)

    def test_no_access_without_completion_opt_in(self):
        with patch.object(lift, "inspect_elf", side_effect=AssertionError("touched input")):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                lift.main([])

    def test_wrong_revision_does_not_launch_tools(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "return42.elf"
            path.write_bytes(elf_bytes())
            with patch.object(lift.subprocess, "check_output", side_effect=AssertionError("launched tool")):
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(lift.main(["--input-complete", "--input", str(path)]), 2)

    def test_run_id_cannot_escape_local_output(self):
        with patch.object(lift, "inspect_elf", side_effect=AssertionError("touched input")):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                lift.main(["--input-complete", "--run-id", "../../public"])

    def test_native_does_not_touch_input_without_opt_in(self):
        with patch.object(run_native, "fingerprint", side_effect=AssertionError("touched input")):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                run_native.main([])

    def test_native_rejects_wrong_elf_before_starting_process(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            elf = root / "work/local_input/boot.elf"
            elf.parent.mkdir(parents=True)
            elf.write_bytes(elf_bytes())
            with patch.object(run_native, "ROOT", root), patch.object(
                run_native.subprocess, "run", side_effect=AssertionError("launched wrong game")
            ):
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(run_native.main(["--input-complete"]), 2)

    def test_lift_config_uses_relative_paths_and_relative_config_argument(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "Рабочий стол/kit"
            elf = root / "work/local_input/boot.elf"
            elf.parent.mkdir(parents=True)
            elf.write_bytes(b"elf")
            map_file = root / "work/map.csv"
            map_file.write_text("Name,Start,End,Size\nfn,0x1000,0x1004,4\n", encoding="utf-8")
            exe = root / "build/ps2_recomp"
            exe.parent.mkdir(parents=True)
            exe.write_bytes(b"tool")
            root_alias = Path(directory) / "kit-alias"
            try:
                root_alias.symlink_to(root, target_is_directory=True)
            except OSError:
                root_alias = root
            digest = "a" * 64
            with patch.object(lift, "ROOT", root_alias), \
                    patch.object(lift, "expected", return_value=digest), \
                    patch.object(lift, "inspect_elf", return_value={
                        "sha256": digest,
                        "load_segments": [{"flags": 1, "vaddr": 0x1000, "filesz": 4}],
                    }), \
                    patch.object(lift, "fingerprint", return_value={"sha256": digest}), \
                    patch.object(lift, "recompiler_executable", return_value=exe), \
                    patch.object(lift.subprocess, "check_output", side_effect=[lift.TOOL_COMMIT, ""]), \
                    patch.object(lift.subprocess, "run") as run, \
                    contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                run.return_value.returncode = 0
                result = lift.main([
                    "--input-complete",
                    "--input", str(elf),
                    "--map", str(map_file),
                    "--run-id", "lift-011",
                ])
            self.assertEqual(result, 0)
            cfg = root / "work/lift-011/config.toml"
            text = cfg.read_text(encoding="utf-8")
            self.assertIn('input = "work/local_input/boot.elf"', text)
            self.assertIn('ghidra_output = "work/map.csv"', text)
            self.assertIn('output = "generated/lift-011"', text)
            self.assertNotIn(str(root), text)
            self.assertNotIn("Рабочий", text)
            command = run.call_args.args[0]
            self.assertEqual(command[-1], "work/lift-011/config.toml")
            self.assertFalse(Path(command[-1]).is_absolute())
            self.assertEqual(Path(run.call_args.kwargs["cwd"]).resolve(), root.resolve())

    def test_map_rejects_bounding_interval_with_hole(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            elf = root / "fixture.elf"
            elf.write_bytes(elf_bytes())
            info = inspect_elf(elf)
            path = root / "map.csv"
            path.write_text("Name,Start,End,Size\nf,0x1000,0x100c,8\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                lift.validate_map(path, info)
            path.write_text("Name,Start,End,Size\nf,0x1000,0x1004,4\ng,0x1008,0x100c,4\n", encoding="utf-8")
            self.assertEqual(lift.validate_map(path, info), 2)
            path.write_text("Name,Start,End,Size\nf,0x1000,0x1008,8\ng,0x1004,0x100c,8\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                lift.validate_map(path, info)


if __name__ == "__main__":
    unittest.main()
