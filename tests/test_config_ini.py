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
    def test_gpu_scale_is_optional_and_limited_to_one_or_two(self):
        Ini(TEMPLATE).validate()
        Ini(TEMPLATE.replace("gpu_scale=1\n", "")).validate()
        for scale in ("1", "2"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "gpu_scale", scale)
            candidate.validate()
        for scale in ("0", "3", "-1", "garbage"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "gpu_scale", scale)
            with self.assertRaisesRegex(ValueError, "Graphics/gpu_scale"):
                candidate.validate()

    def test_graphics_aspect_validation_and_old_config(self):
        Ini(TEMPLATE).validate()
        old = TEMPLATE.replace("aspect=16:9\n", "")
        Ini(old).validate()
        for aspect in ("16:9", "4:3"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "aspect", aspect)
            candidate.validate()
        for aspect in ("16:10", "4:4", "", "16 :9"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "aspect", aspect)
            with self.assertRaisesRegex(ValueError, "Graphics/aspect"):
                candidate.validate()

    def test_game_window_pair_validation_and_old_config(self):
        Ini(TEMPLATE).validate()
        old = TEMPLATE.replace("game_width=0\n", "").replace("game_height=0\n", "")
        Ini(old).validate()
        candidate = Ini(TEMPLATE)
        candidate.set("Graphics", "game_width", 0)
        candidate.set("Graphics", "game_height", 0)
        candidate.validate()
        candidate.set("Graphics", "game_width", "00")
        candidate.set("Graphics", "game_height", "00")
        candidate.validate()
        for width, height in (("1280", "720"), ("16384", "16384")):
            candidate.set("Graphics", "game_width", width)
            candidate.set("Graphics", "game_height", height)
            candidate.validate()
        for width, height in (("1280", "0"), ("-1", "720"), ("garbage", "720"),
                              ("16385", "720"), ("2147483648", "720")):
            candidate.set("Graphics", "game_width", width)
            candidate.set("Graphics", "game_height", height)
            with self.assertRaisesRegex(ValueError, "Graphics"):
                candidate.validate()
        candidate = Ini(old)
        candidate.set("Graphics", "game_width", 1280)
        with self.assertRaisesRegex(ValueError, "Graphics"):
            candidate.validate()

    def test_active_slot_validation(self):
        Ini(TEMPLATE).validate()
        for slot in ("1", "2", "10", "999", "2147483647"):
            Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()
        for slot in ("0", "-1", "2147483648", "garbage"):
            with self.assertRaisesRegex(ValueError, "invalid Saves/active_slot"):
                Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()

    def test_mouse_validation_and_old_template_compatibility(self):
        Ini(TEMPLATE).validate()
        self.assertEqual(Ini(TEMPLATE).get("Mouse", "invert_y"), "1")
        old = TEMPLATE[:TEMPLATE.index("[Mouse]")] + TEMPLATE[TEMPLATE.index("[Audio]"):]
        Ini(old).validate()
        for key, value in (("sensitivity", "0.0001"), ("sensitivity", "1"),
                           ("center_rate", "0"), ("center_rate", "1"),
                           ("invert_x", "0"), ("invert_y", "1")):
            candidate = Ini(TEMPLATE)
            candidate.set("Mouse", key, value)
            candidate.validate()
        for key, value in (("sensitivity", "nan"), ("sensitivity", "+0.005"),
                           ("sensitivity", "0.0_05"), ("sensitivity", "0.00009"),
                           ("sensitivity", "1.01"), ("center_rate", "inf"),
                            ("center_rate", "-0.1"), ("invert_x", "true"),
                           ("invert_y", "2")):
            with self.assertRaisesRegex(ValueError, "Mouse"):
                candidate = Ini(TEMPLATE)
                candidate.set("Mouse", key, value)
                candidate.validate()

    def test_debug_test_menu_validation(self):
        Ini(TEMPLATE).validate()
        for value in ("0", "1"):
            candidate = Ini(TEMPLATE)
            candidate.set("Debug", "test_menu", value)
            candidate.validate()
        for value in ("true", "2", ""):
            candidate = Ini(TEMPLATE)
            candidate.set("Debug", "test_menu", value)
            with self.assertRaisesRegex(ValueError, "Debug/test_menu"):
                candidate.validate()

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
