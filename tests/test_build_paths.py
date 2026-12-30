"""Cross-target build path selection for the native build scripts."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import build_paths


class BuildPathTests(unittest.TestCase):
    def test_linux_and_windows_roots_stay_separate(self):
        root = Path("checkout")
        self.assertEqual(build_paths.build_root(root, windows=False), root / "build/linux")
        self.assertEqual(build_paths.build_root(root, windows=True), root / "build")

    def test_existing_single_and_release_layouts_are_found(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recompiler = build_paths.recompiler_executable(root, windows=False)
            runner = build_paths.runner_executable(root, windows=True)
            self.assertEqual(recompiler, root / "build/linux/ps2recomp-tools/ps2xRecomp/ps2_recomp")
            self.assertEqual(runner, root / "build/native/ps2xRuntime/ps2EntryRunner.exe")
            recompiler.parent.mkdir(parents=True)
            recompiler.write_bytes(b"tool")
            runner.parent.mkdir(parents=True)
            runner.write_bytes(b"runner")
            self.assertEqual(build_paths.recompiler_executable(root, windows=False), recompiler)
            self.assertEqual(build_paths.runner_executable(root, windows=True), runner)
            release = runner.parent / "Release/ps2EntryRunner.exe"
            release.parent.mkdir()
            release.write_bytes(b"release")
            runner.unlink()
            self.assertEqual(build_paths.runner_executable(root, windows=True), release)

    def test_relative_to_root_keeps_repo_paths_relative_and_outside_absolute(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "Рабочий стол/kit"
            inside = root / "work/functions.csv"
            outside = Path(directory) / "other/file.csv"
            self.assertEqual(build_paths.relative_to_root(inside, root), "work/functions.csv")
            self.assertEqual(build_paths.relative_to_root(outside, root), outside.resolve().as_posix())

    @unittest.skipIf(os.name == "nt", "Windows runs .exe files directly")
    def test_cross_build_executable_uses_wine_when_available(self):
        exe = Path("/tmp/tool.exe")
        with patch.object(build_paths.shutil, "which", return_value="/usr/bin/wine"):
            self.assertEqual(build_paths.executable_command(exe), ["/usr/bin/wine", "/tmp/tool.exe"])
        with patch.object(build_paths.shutil, "which", return_value=None):
            self.assertEqual(build_paths.executable_command(exe), ["/tmp/tool.exe"])
        self.assertEqual(build_paths.executable_command(Path("/tmp/tool")), ["/tmp/tool"])

    def test_environment_toolchain_selects_windows(self):
        with patch.dict(build_paths.os.environ, {"CMAKE_TOOLCHAIN_FILE": "/tools/windows-toolchain.cmake"}):
            self.assertTrue(build_paths.target_is_windows())
        if os.name != "nt":
            with patch.dict(build_paths.os.environ, {"CMAKE_TOOLCHAIN_FILE": ""}):
                self.assertFalse(build_paths.target_is_windows())


if __name__ == "__main__":
    unittest.main()
