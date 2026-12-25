from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class DirectInputOverlayTests(unittest.TestCase):
    def test_verified_unique_anchors_and_runtime_hooks(self):
        overlay = (ROOT / "native/runner/cmake/direct_input.cmake").read_text()
        source = (ROOT / "native/runner/direct_input.cpp").read_text()
        self.assertIn("file(SHA256", overlay)
        self.assertIn("if(NOT duplicate LESS 0)", overlay)
        self.assertIn("if(NOT read_matches EQUAL 1 OR NOT generic_matches EQUAL 1)", overlay)
        self.assertIn("directInputBypassPadRead(rdram, ctx)", overlay)
        self.assertIn("directInputFillGeneric(rdram, ctx)", overlay)
        self.assertIn('std::getenv("DRAKENGARD_LEGACY_PAD")', source)
        self.assertIn("getLastVirtualPadInput(input)", source)

    def test_mouse_camera_uses_unique_verified_tick_and_ground_hooks(self):
        overlay = (ROOT / "native/runner/cmake/mouse_camera.cmake").read_text()
        source = (ROOT / "native/runner/direct_input.cpp").read_text()
        self.assertIn('set(anchor "label_197468:', overlay)
        self.assertIn('set(anchor "label_13ff7c:', overlay)
        self.assertIn("if(NOT duplicate LESS 0)", overlay)
        self.assertIn("directInputApplyMouseLook(rdram, ctx)", overlay)
        self.assertIn("directInputMouseTick(rdram, ctx)", overlay)
        self.assertIn("0x00346f90u", source)
        self.assertIn("-0.6f, 0.6f)", source)
        self.assertIn("mouseDx = mouseDy = 0", source)
        self.assertIn("tickPending = true", source)
        self.assertIn("readLe32(rdram, suppression) != 0", source)
        self.assertIn("if (freeze) mousePitch = 0;", source)
        self.assertIn("if (!freeze) mousePitch = std::clamp(mousePitch +", source)
        self.assertIn("tickPending = false;\n    }\n    if (freeze) mousePitch = 0;", source)
        self.assertIn("directInputCameraControlActive()", source)
        self.assertIn("decayMouseOffset(mouseYaw, current.mouseCenterRate, elapsed)", source)
        self.assertIn("DirectInputSettings current;", source)
        self.assertIn("camera + 0x140", source)
        self.assertIn("if (!scripted)", source)

    def test_mouse_capture_requires_active_ground_camera(self):
        source = (ROOT / "native/runner/host_pad_input.cpp").read_text()
        header = (ROOT / "native/runner/direct_input.h").read_text()
        self.assertIn("bool directInputCameraControlActive();", header)
        self.assertIn("drakengard::directInputCameraControlActive()", source)

    def test_mouse_settings_are_configured_not_environment_driven(self):
        source = (ROOT / "native/runner/direct_input.cpp").read_text()
        header = (ROOT / "native/runner/direct_input.h").read_text()
        self.assertIn("struct DirectInputSettings", header)
        self.assertIn("void configureDirectInput(const DirectInputSettings& settings);", header)
        for name in ("DRAKENGARD_MOUSE_SENSITIVITY", "DRAKENGARD_MOUSE_INVERT_X",
                     "DRAKENGARD_MOUSE_INVERT_Y", "DRAKENGARD_MOUSE_CENTER_RATE"):
            self.assertNotIn(name, source)
        self.assertIn("std::clamp(configured.mouseCenterRate, 0.0f, 1.0f)", source)

    def test_ee_ram_range_accepts_generic_input_objects_and_packets(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for direct-input RAM bounds")
        code = r'''
#include "direct_input.h"
#include <cassert>
int main() {
    using drakengard::directInputRamRangeValid;
    assert(directInputRamRangeValid(0x346850, 0x30));
    assert(directInputRamRangeValid(0x3468f0, 0x30));
    assert(directInputRamRangeValid(0x346860, 32));
    assert(directInputRamRangeValid(0x346900, 32));
    assert(!directInputRamRangeValid(0x02000000, 1));
    assert(!directInputRamRangeValid(0x01ffffff, 2));
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = Path(temp) / "direct_input_bounds.cpp"
            exe = Path(temp) / "direct_input_bounds"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++20", "-Wall", "-Wextra", "-I",
                 str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
