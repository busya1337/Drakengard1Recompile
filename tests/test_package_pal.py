"""ISO-only package layout and safe cleanup."""
import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import build_paths
import package_pal
from config_ini import Ini


class PackageTests(unittest.TestCase):
    def test_invalid_or_missing_inherited_perf_overlay_is_packaged_as_simple(self):
        for inherited in ("", "perf_overlay=turbo\n", "perf_overlay=off\n"):
            with self.subTest(inherited=inherited), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                config = root / "config"
                config.mkdir()
                (config / "Drakengard.ini").write_text(
                    "[Config]\nversion=1\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n"
                    "[Graphics]\n; preserved\nlive_scale=2\n", encoding="utf-8")
                iso = root / "disc.iso"
                iso.write_bytes(b"iso")
                runner = build_paths.runner_executable(root)
                runner.parent.mkdir(parents=True)
                runner.write_bytes(b"exe")
                out = root / "out"
                (out / "config").mkdir(parents=True)
                (out / "config/Drakengard.ini").write_text(
                    "[Graphics]\n; user comment\nlive_scale=3\n" + inherited, encoding="utf-8")

                def fingerprint(path):
                    return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
                with patch.object(package_pal, "ROOT", root), \
                        patch.object(package_pal, "fingerprint", side_effect=fingerprint), \
                        patch.object(package_pal, "expected", return_value=fingerprint(iso)["sha256"]), \
                        patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]):
                    package_pal.main()
                ini = Ini.read(out / "config/Drakengard.ini")
                expected = "off" if inherited == "perf_overlay=off\n" else "simple"
                self.assertEqual(ini.get("Graphics", "perf_overlay"), expected)
                self.assertEqual(ini.get("Graphics", "live_scale"), "3")
                self.assertIn("; user comment", ini.text())

    def test_unified_config_preserves_user_sections_and_removes_stale_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "config").mkdir()
            (root / "config/Drakengard.ini").write_text(
                "[Config]\nversion=1\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n"
                "bios=Europe.bin\n[Audio]\n; keep me\nvolume=22\n[Unknown]\nx=y\n")
            iso = root / "disc.iso"
            iso.write_bytes(b"iso")
            work_elf = root / "work/local_input/boot.elf"
            work_elf.parent.mkdir(parents=True)
            work_elf.write_bytes(b"elf")
            runner = build_paths.runner_executable(root)
            runner.parent.mkdir(parents=True)
            runner.write_bytes(b"exe")
            out = root / "out"
            data = out / "data"
            data.mkdir(parents=True)
            for name in ("boot.elf", "boot-plan.bin", "hardware-state.bin", "Europe.bin", "Europe.mec"):
                (data / name).write_bytes(b"stale")

            def fingerprint(path):
                return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            def expected(key):
                return fingerprint(iso if key == "iso" else work_elf)["sha256"]
            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "fingerprint", side_effect=fingerprint), \
                    patch.object(package_pal, "expected", side_effect=expected), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]):
                package_pal.main()
            ini = Ini.read(out / "config/Drakengard.ini")
            self.assertEqual(ini.get("Firmware", "boot_elf"), "data/boot.elf")
            self.assertEqual(ini.get("Firmware", "iso"), Path(os.path.relpath(iso, out)).as_posix())
            self.assertEqual({line.split("=", 1)[0] for line in ini.lines
                              if line.startswith(("boot_elf=", "iso=", "bios="))},
                             {"boot_elf", "iso"})
            self.assertIn("; keep me", ini.text())
            self.assertEqual(ini.get("Unknown", "x"), "y")
            self.assertEqual(list(data.iterdir()), [])
            target = out / ("Drakengard.exe" if runner.suffix.lower() == ".exe" else "Drakengard")
            self.assertTrue(target.is_file())

    def test_packaging_ships_default_bindings_and_preserves_user_bindings(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "config").mkdir()
            (root / "config/Drakengard.ini").write_text(
                "[Config]\nversion=1\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n")
            templates = {
                "Bindings.default_keyboard.ini": "[Bindings]\nversion=2\nprofile=default_keyboard\n",
                "Bindings.default_gamepad.ini": "[Bindings]\nversion=2\nprofile=default_gamepad\n",
            }
            for name, template in templates.items():
                (root / "config" / name).write_text(template)
            iso = root / "disc.iso"
            iso.write_bytes(b"iso")
            runner = build_paths.runner_executable(root)
            runner.parent.mkdir(parents=True)
            runner.write_bytes(b"exe")
            out = root / "out"

            def fingerprint(path):
                return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest()}

            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "fingerprint", side_effect=fingerprint), \
                    patch.object(package_pal, "expected", return_value=fingerprint(iso)["sha256"]), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]):
                package_pal.main()
            destinations = {name: out / "config" / name for name in templates}
            for name, destination in destinations.items():
                self.assertEqual(destination.read_text(encoding="utf-8"), templates[name])
                destination.write_text("user bindings\n", encoding="utf-8")
            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "fingerprint", side_effect=fingerprint), \
                    patch.object(package_pal, "expected", return_value=fingerprint(iso)["sha256"]), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]):
                package_pal.main()
            for destination in destinations.values():
                self.assertEqual(destination.read_text(encoding="utf-8"), "user bindings\n")
            if os.name != "nt":
                victim = root / "victim.ini"
                victim.write_text("victim\n", encoding="utf-8")
                destination = destinations["Bindings.default_keyboard.ini"]
                destination.unlink()
                destination.symlink_to(victim)
                with patch.object(package_pal, "ROOT", root), \
                        patch.object(package_pal, "fingerprint", side_effect=fingerprint), \
                        patch.object(package_pal, "expected", return_value=fingerprint(iso)["sha256"]), \
                        patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]), \
                        self.assertRaises(SystemExit):
                    package_pal.main()
                self.assertEqual(victim.read_text(encoding="utf-8"), "victim\n")
                self.assertTrue(destination.is_symlink())

    def test_rejects_bad_iso_before_output_creation(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            iso = root / "disc.iso"
            iso.write_bytes(b"wrong")
            out = root / "out"
            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "fingerprint", return_value={"sha256": "bad"}), \
                    patch.object(package_pal, "expected", return_value="expected"), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]), \
                    self.assertRaises(SystemExit):
                package_pal.main()
            self.assertFalse(out.exists())

    def test_scripts_have_no_firmware_enrollment_or_copy_path(self):
        scripts = Path(__file__).resolve().parents[1] / "scripts"
        for name in ("build_pal.py", "prepare_pal.py", "package_pal.py"):
            self.assertNotRegex((scripts / name).read_text(), r"BIOS|MEC|firmware-005")


if __name__ == "__main__":
    unittest.main()
