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
        self.assertIn("label_128870:\\n    // 0x128870:", overlay)
        self.assertIn("if (drakengard::directInputUpdatePad(rdram, ctx)) goto label_128884;", overlay)
        self.assertIn("directInputQueryCanonical(rdram, ctx)", overlay)
        self.assertIn("directInputQueryRaw(rdram, ctx)", overlay)
        self.assertIn("directInputReadByte(rdram, ctx)", overlay)
        self.assertIn("fn_001287F0_0x1287f0.cpp", overlay)
        self.assertIn("fn_001288DC_0x1288dc.cpp", overlay)
        self.assertIn("fn_0012893C_0x12893c.cpp", overlay)
        self.assertIn("fn_00128994_0x128994.cpp", overlay)
        self.assertNotIn("void fn_001287F0_0x1287f0(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\\n", overlay)
        self.assertIn("directInputBypassPadRead(rdram, ctx)", overlay)
        self.assertIn("gameInputAdvance(port)", source)
        self.assertIn("GameInputView::Canonical", source)
        self.assertIn("GameInputView::Raw", source)
        self.assertIn('std::getenv("DRAKENGARD_LEGACY_PAD")', source)
        self.assertNotIn("directInputFillGeneric", source)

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
        self.assertIn("gameInputResetMouse()", source)
        self.assertIn("gameInputTakeMouse(tickDx, tickDy)", source)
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
        self.assertIn("isKeyboardDevice(controlSettings.activeKeyboardProfile().device)", source)
        self.assertIn("directInputResetMouseLook()", source)
        direct = (ROOT / "native/runner/direct_input.cpp").read_text()
        self.assertIn("tickDx = tickDy = 0", direct)
        self.assertIn("mouseYaw = mousePitch = 0", direct)
        self.assertIn("groundCameraControlActive.store(false", direct)

    def test_mouse_reset_request_is_consumed_on_game_thread_hooks(self):
        source = (ROOT / "native/runner/direct_input.cpp").read_text()
        self.assertIn("void directInputRequestMouseLookReset()", source)
        self.assertIn("mouseLookResetRequested.exchange(false", source)
        self.assertLess(source.index("consumeMouseLookReset();", source.index("void directInputMouseTick")),
                        source.index("gameInputTakeMouse(tickDx, tickDy)"))
        self.assertLess(source.index("consumeMouseLookReset();", source.index("void directInputApplyMouseLook")),
                        source.index("if (tickPending)", source.index("void directInputApplyMouseLook")))
        for field in ("tickDx = tickDy = 0", "tickPending = false", "mouseYaw = mousePitch = 0",
                      "mouseCamera = 0", "mouseTick = lastDecayTick = 0",
                      "lastGroundCameraApplyNs.store(0", "groundCameraControlActive.store(false"):
            self.assertIn(field, source)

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

    def test_game_input_state_mapping_repeat_cache_and_mouse(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for unified game input")
        code = r'''
#include "game_input.h"
#include <cassert>
int main() {
    using namespace drakengard;
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held) == 0);
    assert(gameInputRead(GameInputView::Raw, 1, GameInputSelector::Held) == 0);
    assert(gameInputReadByte(1, 0) == 127 && gameInputReadByte(1, 4) == 255);

    VirtualPadInput input;
    input.connected = true;
    constexpr uint32_t buttons = 0x4008u | 0x10u | 0x20u | 0x40u | 0x80u | 0x1000u;
    input.buttons = static_cast<uint16_t>(~buttons);
    input.axes = {11, 22, 0x57, 0xa9};
    for (unsigned i = 0; i < input.pressure.size(); ++i) input.pressure[i] = static_cast<uint8_t>(30 + i);
    gameInputPublish(0, input);
    assert(gameInputReadByte(0, 0) == 127 && gameInputReadByte(0, 3) == 127);
    assert(gameInputReadByte(0, 4) == 255 && gameInputReadByte(0, 15) == 255);
    assert(gameInputReadByte(0, 16) == 0);
    gameInputAdvance(0);
    assert(gameInputReadByte(0, 0) == 11 && gameInputReadByte(0, 3) == 0xa9);
    assert(gameInputReadByte(0, 4) == 30 && gameInputReadByte(0, 15) == 41);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held) == buttons);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == buttons);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == buttons);
    assert(gameInputRead(GameInputView::Canonical, 0, GameInputSelector::Held) == 0x7fu);
    for (int i = 0; i < 21; ++i) gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == 0);
    gameInputAdvance(0); // 22 unchanged advances: threshold not passed yet.
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == 0);
    gameInputAdvance(0); // 23rd unchanged advance: counter 0 is tested before increment.
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == buttons);
    for (int i = 0; i < 3; ++i) gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == 0);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == buttons);

    input.axes = {33,44,55,66};
    input.pressure.fill(77);
    gameInputPublish(0, input);
    assert(gameInputReadByte(0, 0) == 11 && gameInputReadByte(0, 4) == 30);
    gameInputAdvance(0);
    assert(gameInputReadByte(0, 0) == 33 && gameInputReadByte(0, 3) == 66);
    assert(gameInputReadByte(0, 4) == 77 && gameInputReadByte(0, 15) == 77);
    input.buttons = 0xffff;
    input.axes = {127,127,127,127};
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held) == 0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Repeat) == 0);

    input.buttons = 0xfffe;
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held, 12) == 1);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held, 11) == 0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held, 12) == 1);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held, 11) == 1);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held, 12) == 0);

    gameInputAccumulateMouse(1.25f, -2.5f);
    float dx{}, dy{};
    gameInputTakeMouse(dx, dy);
    assert(dx == 1.25f && dy == -2.5f);
    gameInputTakeMouse(dx, dy);
    assert(dx == 0 && dy == 0);
    gameInputAccumulateMouse(1, 1);
    gameInputResetMouse();
    gameInputTakeMouse(dx, dy);
    assert(dx == 0 && dy == 0);
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = Path(temp) / "game_input_test.cpp"
            exe = Path(temp) / "game_input_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                 "-I", str(ROOT / "native/runner"), str(src),
                 str(ROOT / "native/runner/game_input.cpp"), "-o", str(exe)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
