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
        (self.root / "config").mkdir()
        (self.root / "config/Drakengard.ini").write_text(
            (Path(__file__).resolve().parents[1] / "config/Drakengard.ini").read_text(encoding="utf-8"),
            encoding="utf-8")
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
        packaged = (output / "config/Drakengard.ini").read_text(encoding="utf-8")
        for index, (_, key) in enumerate(FILES):
            self.assertIn(f"{key}_sha256={self.hashes[key]}", packaged)
            self.assertEqual(fingerprint(output / "data" / Path(FILES[index][0]).name)["sha256"],
                             self.hashes[key])
        self.assertEqual((output / "Drakengard.exe").read_bytes(), b"runner")
        for name in ("Drakengard.ini", "volume.txt", "gs-live-scale.txt"):
            self.assertFalse((output / name).exists())

    def test_repackage_preserves_preferences_and_unknown_sections(self):
        output = self.root / "out"
        self.package(output)
        path = output / "config/Drakengard.ini"
        path.write_text(path.read_text() + "\n[Audio]\nvolume=42\n[Launcher]\nwindow_width=1440\n"
                        "[Saves]\nactive_card=saves/custom.ps2\n[Input.profile.pad]\ndevice=2\n"
                        "[Unknown]\nkeep=yes\n", encoding="utf-8")
        self.package(output)
        result = path.read_text()
        for expected in ("volume=42", "window_width=1440", "active_card=saves/custom.ps2",
                         "[Input.profile.pad]\ndevice=2", "[Unknown]\nkeep=yes"):
            self.assertIn(expected, result)

    def test_legacy_preferences_migrate_before_removal(self):
        output = self.root / "out"
        (output / "config").mkdir(parents=True)
        (output / "config/launcher.ini").write_text(
            "[audio]\nlastVolume=80\n[window]\nwidth=1440\n", encoding="utf-8")
        (output / "config/controls.ini").write_text(
            "[controls]\nversion=1\nactive=pad\n[profile.pad]\ndevice=2\n", encoding="utf-8")
        (output / "volume.txt").write_text("77\n")
        (output / "gs-live-scale.txt").write_text("3\n")
        self.package(output)
        result = (output / "config/Drakengard.ini").read_text()
        for expected in ("volume=77", "last_volume=80", "window_width=1440", "live_scale=3",
                         "[Input.profile.pad]\ndevice=2"):
            self.assertIn(expected, result)
        for name in ("config/launcher.ini", "config/controls.ini", "volume.txt", "gs-live-scale.txt"):
            self.assertFalse((output / name).exists())

    def test_malformed_existing_config_is_retained_and_not_overwritten(self):
        output = self.root / "out"
        path = output / "config/Drakengard.ini"
        path.parent.mkdir(parents=True)
        path.write_text("[Firmware]\niso=old\nbroken line\n", encoding="utf-8")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(path.read_text(), "[Firmware]\niso=old\nbroken line\n")

    def test_malformed_legacy_ini_aborts_without_changing_config_or_sources(self):
        for filename in ("config/controls.ini", "config/launcher.ini"):
            with self.subTest(filename=filename):
                output = self.root / ("out-" + Path(filename).stem)
                legacy = output / filename
                legacy.parent.mkdir(parents=True)
                original = "[broken\n"
                legacy.write_text(original, encoding="utf-8")
                unified = output / "config/Drakengard.ini"
                with self.assertRaises(SystemExit):
                    self.package(output)
                self.assertEqual(legacy.read_text(encoding="utf-8"), original)
                self.assertFalse(unified.exists())

    def test_invalid_legacy_profile_aborts_without_removing_controls(self):
        output = self.root / "out"
        controls = output / "config/controls.ini"
        controls.parent.mkdir(parents=True)
        controls.write_text("[Profile.bad name]\ndevice=2\n", encoding="utf-8")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertTrue(controls.exists())

    def test_legacy_symlink_refused_before_touching_victim(self):
        output = self.root / "out"
        output.mkdir()
        victim = self.root / "victim"
        victim.write_text("keep")
        try:
            (output / "volume.txt").symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_text(), "keep")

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
            (output / "config").mkdir()
            (output / "config/Drakengard.ini").symlink_to(victim)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)
        self.assertEqual(victim.read_bytes(), b"keep")

    def test_config_directory_symlink_refused(self):
        output = self.root / "out"
        output.mkdir()
        victim = self.root / "config-victim"
        victim.mkdir()
        try:
            (output / "config").symlink_to(victim, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")
        with self.assertRaises(SystemExit):
            self.package(output)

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
