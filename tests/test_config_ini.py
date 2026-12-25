from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from config_ini import Ini
from config_ini import migrate_legacy
import tempfile


TEMPLATE = (Path(__file__).resolve().parents[1] / "config/Drakengard.ini").read_text(
    encoding="utf-8")


class IniDuplicateSectionTests(unittest.TestCase):
    def test_active_slot_validation(self):
        Ini(TEMPLATE).validate()
        for slot in ("1", "2", "10", "999", "2147483647"):
            Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()
        for slot in ("0", "-1", "2147483648", "garbage"):
            with self.assertRaisesRegex(ValueError, "invalid Saves/active_slot"):
                Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()

    def test_get_set_and_validate_across_duplicate_sections(self):
        ini = Ini(TEMPLATE + "\n[Audio]\nvolume=17\n[Audio]\nlast_volume=42\n")
        self.assertEqual(ini.get("Audio", "volume"), "17")
        self.assertEqual(ini.get("Audio", "last_volume"), "42")
        ini.set("Audio", "volume", 18)
        self.assertEqual(ini.get("Audio", "volume"), "18")
        ini.set("Audio", "new", "yes")
        self.assertIn("[Audio]\nlast_volume=42\nnew=yes", ini.text())
        ini.validate()
        self.assertEqual(ini.text().count("[Audio]"), 3)

    def test_merge_combines_all_duplicate_source_sections(self):
        target = Ini(TEMPLATE)
        target.merge_sections(Ini("[Audio]\nvolume=17\n[Audio]\nlast_volume=42\n"))
        self.assertEqual(target.get("Audio", "volume"), "17")
        self.assertEqual(target.get("Audio", "last_volume"), "42")
        target.validate()

    def test_replace_and_remove_cover_all_duplicate_sections(self):
        ini = Ini("[Audio]\nvolume=17\n[Other]\nx=1\n[Audio]\nlast_volume=42\n")
        ini.replace_section("Audio", "volume=5")
        self.assertEqual(ini.get("Audio", "volume"), "5")
        self.assertIsNone(ini.get("Audio", "last_volume"))
        self.assertEqual(ini.text().count("[Audio]"), 1)
        ini.remove_section("Audio")
        self.assertIsNone(ini.get("Audio", "volume"))

    def test_migration_skips_invalid_controls_section_but_keeps_valid_one(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / "config"
            config.mkdir()
            (config / "controls.ini").write_text(
                "[controls]\nactive=bad value\n[profile.pad]\ndevice=2\n", encoding="utf-8")
            ini = Ini(TEMPLATE)
            migrate_legacy(ini, directory)
            self.assertEqual(ini.get("Input", "active"), "default")
            self.assertEqual(ini.get("Input.profile.pad", "device"), "2")

    def test_migration_canonicalizes_legacy_profile_section(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / "config"
            config.mkdir()
            (config / "controls.ini").write_text(
                "[Profile.foo]\ndevice=2\n", encoding="utf-8")
            ini = Ini(TEMPLATE)
            migrate_legacy(ini, directory)
            self.assertEqual(ini.get("Input.profile.foo", "device"), "2")

    def test_validation_rejects_mixed_case_unified_profile_section(self):
        with self.assertRaisesRegex(ValueError, "invalid input profile name"):
            Ini(TEMPLATE + "\n[Input.Profile.foo]\ndevice=2\n").validate()


if __name__ == "__main__":
    unittest.main()
