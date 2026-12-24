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


class FingerprintManifestTests(unittest.TestCase):
    def test_iso_only_keys_and_header(self):
        self.assertEqual(fingerprints.KEYS, {"elf", "iso", "kernel_image"})
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / "manifest.json"
            manifest.write_text(json.dumps({"schema": 1, "profile": fingerprints.PROFILE,
                "sha256": dict.fromkeys(fingerprints.KEYS, "a" * 64)}))
            with patch.object(fingerprints, "ROOT", root), patch.object(fingerprints, "MANIFEST", manifest), patch.object(fingerprints, "HEADER", root / "fingerprints.h"):
                fingerprints.write_header()
                header = (root / "fingerprints.h").read_text()
            self.assertIn("LocalElfSha256", header)
            self.assertIn("LocalIsoSha256", header)
            self.assertNotIn("LocalBiosSha256", header)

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
            data = {"schema": 1, "profile": fingerprints.PROFILE, "sha256": hashes}
            path.write_text(json.dumps(data), encoding="utf-8")
            self.assertEqual(fingerprints.read_manifest(path), hashes)
            hashes["elf"] = "invalid"
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                fingerprints.read_manifest(path)
            hashes.pop("elf")
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                fingerprints.read_manifest(path)


if __name__ == "__main__":
    unittest.main()
