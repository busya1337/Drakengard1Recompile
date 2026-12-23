import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import package_pal
from intake import fingerprint


FILES = [
    ("iop-boot-plan-001/boot-plan.bin", "boot_plan"),
    ("iop-hardware-002/hardware-state.bin", "hardware_state"),
    ("pcsx2-reference/bios/Europe.bin", "bios"),
    ("pcsx2-reference/bios/Europe.mec", "mec"),
]


class PackagePalTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.work = self.root / "work"
        for name, _ in FILES:
            path = self.work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        self.iso = self.root / "game.iso"
        self.iso.write_bytes(b"iso")
        self.runner = self.root / "Drakengard.exe"
        self.runner.write_bytes(b"runner")
        self.dll = self.root / "runtime.dll"
        self.dll.write_bytes(b"dll")
        self.hashes = {key: fingerprint(self.work / name)["sha256"] for name, key in FILES}
        self.hashes["iso"] = fingerprint(self.iso)["sha256"]

    def package(self, output):
        with patch.object(package_pal, "ROOT", self.root), \
                patch.object(package_pal, "runner_executable", return_value=self.runner), \
                patch.object(package_pal, "expected", side_effect=self.hashes.__getitem__), \
                patch.object(sys, "argv", ["package_pal.py", str(self.iso), "--out", str(output)]):
            package_pal.main()

    def test_normal_package_has_expected_hashes(self):
        output = self.root / "out"
        self.package(output)
        lines = (output / "Drakengard.ini").read_text(encoding="utf-8").splitlines()
        for index, (_, key) in enumerate(FILES):
            self.assertEqual(lines[3 + index * 2], self.hashes[key])
            self.assertEqual(fingerprint(output / "data" / Path(FILES[index][0]).name)["sha256"],
                             self.hashes[key])
        self.assertEqual((output / "Drakengard.exe").read_bytes(), b"runner")
        self.assertEqual((output / "volume.txt").read_text(), "5\n")
        self.assertEqual((output / "gs-live-scale.txt").read_text(), "1\n")

    def test_data_symlink_refused_without_touching_victim(self):
        output = self.root / "out"
        (output / "data").mkdir(parents=True)
        victim = self.root / "victim"
        victim.write_bytes(b"keep")
        try:
            (output / "data/boot-plan.bin").symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_bytes(), b"keep")

    def test_ini_symlink_refused_without_touching_victim(self):
        output = self.root / "out"
        output.mkdir()
        victim = self.root / "victim"
        victim.write_bytes(b"keep")
        try:
            (output / "Drakengard.ini").symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_bytes(), b"keep")

    def test_runner_dll_symlink_refused_without_touching_victim(self):
        self.runner = self.root / "Drakengard.exe"
        output = self.root / "out"
        output.mkdir()
        victim = self.root / "victim"
        victim.write_bytes(b"keep")
        try:
            (output / self.runner.name).symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_bytes(), b"keep")

    def test_runtime_dll_symlink_refused_without_touching_victim(self):
        output = self.root / "out"
        output.mkdir()
        victim = self.root / "victim"
        victim.write_bytes(b"keep")
        try:
            (output / self.dll.name).symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_bytes(), b"keep")

    def test_hardlinked_data_destination_replaces_only_package_link(self):
        output = self.root / "out"
        (output / "data").mkdir(parents=True)
        other = self.root / "other-link"
        other.write_bytes(b"old")
        try:
            os.link(other, output / "data/boot-plan.bin")
        except (OSError, NotImplementedError):
            self.skipTest("hardlinks unavailable")
        self.package(output)
        self.assertEqual(other.read_bytes(), b"old")
        self.assertEqual((output / "data/boot-plan.bin").read_bytes(),
                         (self.work / FILES[0][0]).read_bytes())


if __name__ == "__main__":
    unittest.main()
