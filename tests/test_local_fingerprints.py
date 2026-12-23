"""Local fingerprint validation uses synthetic hashes only."""
import json
import importlib
from unittest.mock import patch
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import local_fingerprints as fingerprints
from config_ini import Ini


class FingerprintManifestTests(unittest.TestCase):
    def test_cross_drive_paths_are_omitted(self):
        import intake
        with patch.object(intake.os.path, "relpath", side_effect=ValueError("different drives")):
            self.assertIsNone(intake.relative_label(Path("C:/input.iso"), Path("D:/project")))
        self.assertEqual(intake.relative_label(Path("project/input.iso"), Path("project")), "input.iso")

    def test_firmware_import_does_not_require_manifest(self):
        import prepare_firmware
        with patch.object(fingerprints, "expected", side_effect=AssertionError("manifest accessed")):
            importlib.reload(prepare_firmware)

    def test_valid_and_invalid_manifests(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "manifest.json"
            hashes = dict.fromkeys(fingerprints.KEYS, "a" * 64)
            data = {"schema": 1, "profile": fingerprints.PROFILE,
                    "input_sizes": {"iso": 1}, "sha256": hashes}
            path.write_text(json.dumps(data), encoding="utf-8")
            self.assertEqual(fingerprints.read_manifest(path), hashes)
            for change in (
                lambda d: d["sha256"].pop("elf"),
                lambda d: d["sha256"].__setitem__("elf", "A" * 64),
            ):
                broken = json.loads(json.dumps(data))
                change(broken)
                path.write_text(json.dumps(broken), encoding="utf-8")
                with self.assertRaises(ValueError):
                    fingerprints.read_manifest(path)
            for value in (None, [], {"iso": 0}, {"iso": True}):
                broken = json.loads(json.dumps(data))
                broken["input_sizes"] = value
                path.write_text(json.dumps(broken), encoding="utf-8")
                with self.assertRaises(ValueError):
                    fingerprints.read_manifest(path)
            broken = json.loads(json.dumps(data))
            broken["profile"] = "OTHER"
            path.write_text(json.dumps(broken), encoding="utf-8")
            with self.assertRaises(ValueError):
                fingerprints.read_manifest(path)
            path.write_text("{", encoding="utf-8")
            with self.assertRaises(ValueError):
                fingerprints.read_manifest(path)

    def test_public_profile_is_valid_and_complete(self):
        hashes = fingerprints.read_manifest()
        self.assertEqual(set(hashes), fingerprints.KEYS)
        self.assertEqual(fingerprints.expected("mec"), hashes["mec"])

    def test_unified_config_template_matches_public_firmware_profile(self):
        root = Path(__file__).resolve().parents[1]
        template = Ini.read(root / "config/Drakengard.ini")
        for section in ("Firmware", "Input", "Audio", "Graphics", "Launcher", "Saves", "Debug"):
            self.assertIn(section, template._sections())
        for key in ("boot_plan", "hardware_state", "bios", "mec"):
            self.assertEqual(template.get("Firmware", key + "_sha256"), fingerprints.expected(key))

    def test_write_header_creates_missing_work_directory(self):
        hashes = dict.fromkeys(fingerprints.KEYS, "a" * 64)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            header = root / "work/fingerprints.h"
            with patch.object(fingerprints, "ROOT", root), \
                    patch.object(fingerprints, "HEADER", header), \
                    patch.object(fingerprints, "read_manifest", return_value=hashes):
                fingerprints.write_header()
            self.assertEqual(header.read_text(encoding="utf-8"), (
                "// Generated locally from the public profile.\n#pragma once\n"
                'inline constexpr char LocalElfSha256[] = "' + hashes["elf"] + '";\n'
                'inline constexpr char LocalIsoSha256[] = "' + hashes["iso"] + '";\n'
                'inline constexpr char LocalBiosSha256[] = "' + hashes["bios"] + '";\n'
            ))

    def test_runner_fingerprints_use_public_profile(self):
        root = Path(__file__).resolve().parents[1]
        for path in (root / "native/runner/cmake/local_fingerprints.cmake",
                     root / "native/runner/overlay.cmake"):
            contents = path.read_text(encoding="utf-8")
            self.assertIn("config/profile.json", contents)
            self.assertNotIn("work/fingerprints.json", contents)

    def test_private_record_agrees_with_public_profile_when_present(self):
        if not fingerprints.MANIFEST.exists():
            self.skipTest("No local private fingerprint record")
        local = json.loads(fingerprints.MANIFEST.read_text(encoding="utf-8"))
        public = fingerprints.read_manifest()
        for key, value in local["sha256"].items():
            self.assertEqual(value, public[key], key)


if __name__ == "__main__":
    unittest.main()
