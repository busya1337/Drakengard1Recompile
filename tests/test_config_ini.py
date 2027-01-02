from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from config_ini import Ini, normalize_perf_overlay
from config_ini import migrate_legacy
import tempfile


TEMPLATE = (Path(__file__).resolve().parents[1] / "config/Drakengard.ini").read_text(
    encoding="utf-8")


class IniDuplicateSectionTests(unittest.TestCase):
    def test_perf_overlay_validation(self):
        Ini(TEMPLATE).validate()
        for value in ("off", "simple", "detailed", "profiler"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "perf_overlay", value)
            candidate.validate()
        for value in ("", "OFF", "Simple", "unknown", "simplex"):
            candidate = Ini(TEMPLATE)
            candidate.set("Graphics", "perf_overlay", value)
            with self.assertRaisesRegex(ValueError, "Graphics/perf_overlay"):
                candidate.validate()
        old = TEMPLATE.replace("perf_overlay=simple\n", "")
        Ini(old).validate()

    def test_perf_overlay_normalization(self):
        for value in ("off", "simple", "detailed", "profiler"):
            ini = Ini("[Graphics]\n; keep me\nlive_scale=2\nperf_overlay=" + value + "\n")
            normalize_perf_overlay(ini)
            self.assertEqual(ini.get("Graphics", "perf_overlay"), value)
            self.assertIn("; keep me", ini.text())
        for value in (None, "turbo"):
            ini = Ini("[Graphics]\n; keep me\nlive_scale=2\n" +
                      ("" if value is None else f"perf_overlay={value}\n"))
            normalize_perf_overlay(ini)
            self.assertEqual(ini.get("Graphics", "perf_overlay"), "simple")
            self.assertEqual(ini.get("Graphics", "live_scale"), "2")
            self.assertIn("; keep me", ini.text())

    def test_active_slot_validation(self):
        Ini(TEMPLATE).validate()
        for slot in ("1", "2", "10", "999", "2147483647"):
            Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()
        for slot in ("0", "-1", "2147483648", "garbage"):
            with self.assertRaisesRegex(ValueError, "invalid Saves/active_slot"):
                Ini(TEMPLATE.replace("active_slot=1", f"active_slot={slot}")).validate()

    def test_active_input_profile_names(self):
        Ini(TEMPLATE).validate()
        for key in ("active", "active_keyboard", "active_gamepad"):
            for value in ("", "bad name", "x" * 33):
                candidate = Ini(TEMPLATE)
                candidate.set("Input", key, value)
                with self.assertRaisesRegex(ValueError, f"Input/{key}"):
                    candidate.validate()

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
            self.assertEqual(ini.get("Input", "active"), "default_keyboard")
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

    def test_input_profile_device_accepts_keyboard_and_arbitrary_gamepad_tokens(self):
        ini = Ini(TEMPLATE)
        for device in ("keyboard", "gamepad0", "gamepad12", "gamepad2147483647", "2"):
            candidate = Ini(ini.text())
            candidate.set("Input.profile.default_keyboard", "device", device)
            candidate.validate()
        for device in ("gamepad", "gamepad01", "gamepad-1", "gamepadx", "gamepad2147483648", "mouse"):
            candidate = Ini(ini.text())
            candidate.set("Input.profile.default_keyboard", "device", device)
            with self.assertRaisesRegex(ValueError, "invalid Input.profile.default_keyboard/device"):
                candidate.validate()

    def test_profile_bindings_must_match_selected_device_type(self):
        reserved = TEMPLATE.replace(
            "[Input.profile.default_keyboard]\ndevice=keyboard\n",
            "[Input.profile.default_keyboard]\ndevice=keyboard\nselect=F11\n")
        with self.assertRaisesRegex(ValueError, "invalid Input.profile"):
            Ini(reserved).validate()
        keyboard = TEMPLATE.replace(
            "[Input.profile.default_keyboard]\ndevice=keyboard\n",
            "[Input.profile.default_keyboard]\ndevice=keyboard\nselect=Backspace\nlx.negative=A\n")
        Ini(keyboard).validate()
        gamepad = TEMPLATE.replace(
            "[Input.profile.default_gamepad]\ndevice=gamepad0\n",
            "[Input.profile.default_gamepad]\ndevice=gamepad0\nselect=SELECT\ncross=CROSS\nlx.negative=LX-\n")
        Ini(gamepad).validate()
        for bad in (
                TEMPLATE.replace("[Input.profile.default_keyboard]\ndevice=keyboard\n",
                                 "[Input.profile.default_keyboard]\ndevice=keyboard\nselect=CROSS\n"),
                TEMPLATE.replace("[Input.profile.default_gamepad]\ndevice=gamepad0\n",
                                 "[Input.profile.default_gamepad]\ndevice=gamepad0\ncross=SOUTH\n"),
                TEMPLATE.replace("[Input.profile.default_gamepad]\ndevice=gamepad0\n",
                                 "[Input.profile.default_gamepad]\ndevice=gamepad0\nselect=Backspace\n")):
            with self.assertRaisesRegex(ValueError, "invalid Input.profile"):
                Ini(bad).validate()

    def test_validation_rejects_mixed_case_unified_profile_section(self):
        with self.assertRaisesRegex(ValueError, "invalid input profile name"):
            Ini(TEMPLATE + "\n[Input.Profile.foo]\ndevice=2\n").validate()


if __name__ == "__main__":
    unittest.main()
