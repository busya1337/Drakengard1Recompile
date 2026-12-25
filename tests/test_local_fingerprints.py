"""Public ISO-only fingerprint profile handling."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import local_fingerprints as fingerprints
from config_ini import Ini


class FingerprintManifestTests(unittest.TestCase):
    def test_public_manifest_and_keys(self):
        hashes = fingerprints.read_manifest()
        self.assertEqual(set(hashes), fingerprints.KEYS)
        self.assertEqual(fingerprints.expected("iso"), hashes["iso"])
        self.assertEqual(fingerprints.KEYS, {"elf", "iso", "kernel_image"})

    def test_manifest_validation(self):
        valid = {"schema": 1, "profile": fingerprints.PROFILE,
                 "input_sizes": {"iso": 1},
                 "sha256": dict.fromkeys(fingerprints.KEYS, "a" * 64)}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "profile.json"
            for sizes in (None, [], {"iso": 0}, {"iso": True}):
                broken = dict(valid, input_sizes=sizes)
                path.write_text(json.dumps(broken))
                with self.assertRaisesRegex(ValueError, "Invalid public fingerprint manifest"):
                    fingerprints.read_manifest(path)
            for hashes in ({}, {**valid["sha256"], "extra": "a" * 64},
                           {**valid["sha256"], "elf": "A" * 64}):
                path.write_text(json.dumps(dict(valid, sha256=hashes)))
                with self.assertRaises(ValueError):
                    fingerprints.read_manifest(path)
            path.write_text(json.dumps(valid))
            self.assertEqual(fingerprints.read_manifest(path), valid["sha256"])

    def test_template_firmware_is_iso_only(self):
        template = Ini.read(ROOT / "config/Drakengard.ini")
        self.assertEqual(template.get("Firmware", "boot_elf"), "data/boot.elf")
        self.assertEqual(template.get("Firmware", "iso"), "game.iso")
        section = None
        firmware_keys = set()
        for line in template.lines:
            if line.startswith("["):
                section = line[1:-1]
            elif section == "Firmware" and "=" in line:
                firmware_keys.add(line.split("=", 1)[0])
        self.assertEqual(firmware_keys, {"boot_elf", "iso"})

    def test_header_uses_only_two_public_hashes_and_creates_parent(self):
        hashes = dict.fromkeys(fingerprints.KEYS, "a" * 64)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            header = root / "work/fingerprints.h"
            with patch.object(fingerprints, "ROOT", root), \
                    patch.object(fingerprints, "HEADER", header), \
                    patch.object(fingerprints, "read_manifest", return_value=hashes):
                fingerprints.write_header()
            self.assertEqual(header.read_text(), (
                "// Generated locally from the public profile.\n#pragma once\n"
                f'inline constexpr char LocalElfSha256[] = "{hashes["elf"]}";\n'
                f'inline constexpr char LocalIsoSha256[] = "{hashes["iso"]}";\n'))

    def test_runner_fingerprints_use_public_profile(self):
        for path in (ROOT / "native/runner/cmake/local_fingerprints.cmake",
                     ROOT / "native/runner/overlay.cmake"):
            contents = path.read_text()
            self.assertIn("config/profile.json", contents)
            self.assertNotIn("work/fingerprints.json", contents)

    def test_private_record_agrees_with_public_profile_when_present(self):
        if not fingerprints.MANIFEST.exists():
            self.skipTest("No local private fingerprint record")
        local = json.loads(fingerprints.MANIFEST.read_text())
        if set(local.get("sha256", {})) != fingerprints.KEYS:
            self.skipTest("Existing local record predates the ISO-only profile")
        public = fingerprints.read_manifest()
        for key, value in local["sha256"].items():
            self.assertEqual(value, public[key], key)


if __name__ == "__main__":
    unittest.main()
