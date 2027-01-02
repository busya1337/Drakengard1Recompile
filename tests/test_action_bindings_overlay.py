from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ActionBindingsOverlayTests(unittest.TestCase):
    def test_runner_loads_action_bindings_and_falls_back_to_legacy(self):
        main = (ROOT / "native/runner/main.cpp").read_text(encoding="utf-8")
        self.assertIn('#include "ActionBindings.h"', main)
        self.assertIn("actionBindingsPath(configDir, activeProfile)", main)
        self.assertIn("loadFile(path, activeProfile, activeDevice, &error)", main)
        self.assertIn("applyActionBindings(controls.profiles.at(state->profile), state->bindings)", main)
        self.assertIn('"[action-bindings] loaded profile="', main)
        self.assertIn('"[action-bindings] warning: "', main)
        self.assertIn("using legacy controls", main)
        self.assertIn("missing bindings file", main)
        self.assertIn("effectiveControls(config, keyboardBindings, gamepadBindings)", main)
        self.assertIn("effectiveControls(cfg, keyboardBindings, gamepadBindings)", main)
        self.assertIn("configureDirectInput({cfg.mouse.sensitivity", main)
        menu = (ROOT / "native/runner/test_menu.cpp").read_text(encoding="utf-8")
        header = (ROOT / "native/runner/test_menu.h").read_text(encoding="utf-8")
        self.assertIn("ActionBindings::fromProfile", menu)
        self.assertIn("candidate.setBinding", menu)
        self.assertIn("candidate.validate()", menu)
        self.assertIn("candidate.findConflicts()", menu)
        self.assertIn("candidate.saveFile", menu)
        self.assertIn("applyBindings(candidate", menu)
        self.assertIn("setBindingWithSwap(candidate, *action, binding", menu)
        self.assertIn("bindingIsNone(next)", menu)
        self.assertIn("candidate.setBinding(descriptor.context, descriptor.id, previous)", menu)
        self.assertIn("candidate.findConflicts()", menu)
        self.assertIn("if (existed && !readFileBytes(path, previous, &why))", menu)
        self.assertIn("readFileBytes(oldBindingsPath, oldBytes, &operationError)", menu)
        self.assertIn("readFileBytes(path, previous, &why)", menu)
        self.assertIn("configureTestMenuControls", header)
        self.assertIn("ActionBindingsRefresh", header)

    def test_overlay_and_config_build_include_action_bindings(self):
        overlay = (ROOT / "native/runner/overlay.cmake").read_text(encoding="utf-8")
        self.assertIn('"${REPO_ROOT}/native/config/ActionBindings.cpp"', overlay)
        cmake = (ROOT / "native/config/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("ActionBindings.cpp", cmake)
        self.assertIn("DRAKENGARD_SOURCE_DIR", cmake)

    def test_default_bindings_templates_cover_catalog_per_device(self):
        contexts = ("[Menu]", "[Ground]", "[Strafe]", "[Aerial]", "[WeaponWheel]",
                    "[Special.Rings]", "[Cutscene]", "[Pause]", "[Common]")
        for profile, device, token in (
                ("default_keyboard", "keyboard", "X"),
                ("default_gamepad", "gamepad0", "SOUTH")):
            with self.subTest(profile=profile):
                path = ROOT / "config" / f"Bindings.{profile}.ini"
                self.assertTrue(path.is_file())
                template = path.read_text(encoding="utf-8")
                self.assertTrue(template.startswith(
                    f"[Bindings]\nversion=2\nprofile={profile}\ndevice={device}\n\n[Menu]\n"))
                for section in contexts:
                    self.assertIn(section + "\n", template)
                self.assertNotIn(".key=", template)
                self.assertNotIn(".pad=", template)
                self.assertIn(f"menu_confirm={token}\n", template)
                self.assertEqual(len([line for line in template.splitlines()
                                      if line and not line.startswith("[") and "=" in line]), 48)
                self.assertTrue(template.endswith("\n"))
                self.assertNotIn("\r", template)

    def test_package_script_preserves_existing_bindings_and_ships_templates(self):
        package = (ROOT / "scripts/package_pal.py").read_text(encoding="utf-8")
        self.assertIn('"Bindings.default_keyboard.ini", "Bindings.default_gamepad.ini"', package)
        self.assertIn("ROOT / \"config\" / bindings_name", package)
        self.assertIn("config_dir / bindings_name", package)
        self.assertIn("if not bindings_destination.exists():", package)
        self.assertIn("Refusing unsafe bindings template", package)


if __name__ == "__main__":
    unittest.main()
