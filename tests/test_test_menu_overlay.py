from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class TestMenuOverlayTests(unittest.TestCase):
    def test_patch_requires_unique_function_anchor_and_inserts_fresh_entry_hook(self):
        overlay = (ROOT / "native/runner/cmake/test_menu.cmake").read_text()
        source = (ROOT / "native/runner/test_menu.cpp").read_text()
        anchor = 'void fn_0013FF00_0x13ff00(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\\n'
        call = "if (drakengard::testMenuGameTick(rdram, ctx, runtime)) return;"
        self.assertIn(anchor, overlay)
        self.assertIn("if(NOT duplicate LESS 0)", overlay)
        self.assertIn("if(NOT matches EQUAL 1)", overlay)
        self.assertIn(call, overlay)
        self.assertIn("ctx->pc != 0x13ff00u", source)
        self.assertIn("if (!testMenuEnabled() || !ctx || ctx->pc != 0x13ff00u) return false;", source)
        header = (ROOT / "native/runner/test_menu.h").read_text()
        self.assertIn("void configureTestMenu(bool enabled, config::ConfigManager* config = nullptr);", header)
        self.assertIn("bool testMenuEnabled();", header)
        self.assertIn("void testMenuUpdateInput();", header)
        self.assertIn("void testMenuDrawOverlay();", header)
        self.assertIn("void testMenuUpdateInput()", source)
        self.assertIn("void testMenuDrawOverlay()", source)
        self.assertIn("std::atomic<bool>", source)
        self.assertIn("IsKeyPressed(KEY_F10)", source)
        self.assertIn('"Control"', source)
        self.assertIn('"Diagnostics"', source)
        self.assertIn("EnableCursor()", source)
        self.assertIn("configManager->snapshot()", source)
        self.assertIn("configManager->updateMouse", source)
        self.assertIn("configManager->updateControls", source)
        self.assertIn("ConfigManager* config", header)
        self.assertIn("addListener", (ROOT / "native/runner/main.cpp").read_text())
        self.assertIn("captureType", source)
        self.assertIn("bool testMenuBindingCaptureActive();", header)
        host = (ROOT / "native/runner/host_pad_input.cpp").read_text()
        self.assertIn("restoreHostPadExitKey()", host)
        self.assertIn("publishCaptureNeutral()", host)
        self.assertIn("captureSuppressed", host)
        self.assertIn("axisCaptureArmed", source)
        self.assertIn("SetExitKey(hostPadWindowHiddenRequested() || escapeBound() ? KEY_NULL : KEY_ESCAPE)", host)
        self.assertIn("testMenuQueueUiAction(HostUiAction::EnableCursor)", source)
        self.assertIn("queuedUiActions.push_back(action)", source)
        self.assertIn("actions.swap(queuedUiActions)", source)
        self.assertIn("for (const auto action : actions) switch (action)", source)
        self.assertNotIn("DRAKENGARD_TEST_MENU", source)
        for label in ('"Profiles"', '"Actions"', '"Axes"', '"Mouse"'):
            self.assertIn(label, source)
        self.assertIn("ActionBindings::fromProfile", source)
        self.assertIn("saveFile", source)
        self.assertIn("configureTestMenuControls", source)
        self.assertNotIn("Create keyboard profile", source)
        self.assertNotIn("Create gamepad profile", source)
        self.assertNotIn("Delete profile", source)
        self.assertIn("std::string(action->id)", source)
        self.assertIn("row < 12", source)
        self.assertIn("static_cast<int>(actions.size()) - 12", source)
        self.assertNotIn("GAMEPAD_AXIS_LEFT_X", source)
        self.assertNotIn("Input event", source)
        self.assertNotIn("Raw gamepad", source)

    def test_presenter_and_test_menu_share_fps_display_state(self):
        rate = (ROOT / "native/runner/gs_present_rate.h").read_text()
        presenter = (ROOT / "native/runner/gs_live_presenter.h").read_text()
        menu = (ROOT / "native/runner/test_menu.cpp").read_text()
        self.assertIn("std::atomic<int>& liveFpsValue()", rate)
        self.assertIn("std::atomic<bool>& liveFpsOverlayHidden()", rate)
        self.assertIn("liveFpsValue().store(static_cast<int>(report->sourceFps + 0.5)", presenter)
        self.assertIn("liveFpsValue().store(-1", presenter)
        self.assertIn("liveFpsOverlayHidden().load(std::memory_order_relaxed)", presenter)
        self.assertIn('#include "gs_present_rate.h"', menu)
        self.assertIn("liveFpsOverlayHidden().store(value", menu)
        self.assertIn("liveFpsValue().load(std::memory_order_relaxed)", menu)
        self.assertIn('"FPS: --"', menu)
        self.assertIn('TextFormat("FPS: %d", fps)', menu)


if __name__ == "__main__":
    unittest.main()
