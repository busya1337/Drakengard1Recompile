import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class InputUpdatingWiringTests(unittest.TestCase):
    def test_reserved_service_hotkeys_share_one_rule(self):
        controls = (ROOT / "native/controls/ControlSettings.h").read_text()
        settings = (ROOT / "native/controls/ControlSettings.cpp").read_text()
        actions = (ROOT / "native/config/ActionBindings.cpp").read_text()
        launcher = (ROOT / "native/launcher/LauncherController.cpp").read_text()
        menu = (ROOT / "native/runner/test_menu.cpp").read_text()
        host = (ROOT / "native/runner/host_pad_input.cpp").read_text()
        qml = (ROOT / "native/launcher/qml/Main.qml").read_text()
        readme = (ROOT / "README.md").read_text()
        self.assertIn("inline bool isReservedControlKey", controls)
        for source in (settings, actions, launcher, menu, host):
            self.assertIn("isReservedControlKey", source)
        self.assertIn("!controller.capturing", qml)
        self.assertIn("F8, F9, F10 and F11 are reserved", readme)
        self.assertNotIn("when F9 is not bound to gameplay", readme)

    def test_presentation_and_input_pump_wiring(self):
        dispatch = (ROOT / "native/runner/cmake/dispatch.cmake").read_text(encoding="utf-8")
        overlay = (ROOT / "native/runner/overlay.cmake").read_text(encoding="utf-8")
        self.assertIn("WindowPresentation presentation", dispatch)
        self.assertIn("presentation.start()", dispatch)
        self.assertIn("presentation.pollCompletion(completed)", dispatch)
        self.assertNotIn("testMenuUpdateInput()", dispatch)
        self.assertNotIn("perfOverlayHandleInput()", dispatch)
        self.assertIn("pollVirtualPadInput()", dispatch)
        self.assertIn("PollInputEvents()", dispatch)
        self.assertNotIn("EndDrawing();", dispatch)
        self.assertIn("window_presentation.cpp", overlay)
        self.assertIn("window_presentation_glx.cpp", overlay)
        self.assertIn("window_presentation_wgl.cpp", overlay)
        perf = (ROOT / "native/runner/perf_overlay.h").read_text(encoding="utf-8")
        self.assertIn("perfOverlayHandleInput", perf)
        self.assertNotIn("if(IsKeyPressed(KEY_F9)", perf)

    def test_platform_input_is_sampled_by_worker_not_render_poll(self):
        header = (ROOT / "native/runner/host_pad_input.h").read_text()
        worker = (ROOT / "native/runner/host_pad_input.cpp").read_text()
        platform = (ROOT / "native/runner/host_arrow_input.cpp").read_text()
        main = (ROOT / "native/runner/main.cpp").read_text()
        self.assertIn("startHostInputThread", header)
        self.assertIn("HostPlatformSample", header)
        self.assertIn("std::thread inputWorker", worker)
        self.assertIn("hostPlatformInputSample", worker)
        self.assertIn("wait_until", worker)
        self.assertIn("controlSettingsMutex", worker)
        self.assertIn("XQueryKeymap", platform)
        self.assertIn("EVIOCGKEY", platform)
        self.assertIn("GetAsyncKeyState", platform)
        self.assertIn("XInputGetState", platform)
        self.assertIn("startHostInputThread();", main)
        self.assertIn("[](PS2Runtime&, void*) { stopHostInputThread(); }", main)

    def test_render_poll_only_publishes_worker_mode_when_active(self):
        source = (ROOT / "native/runner/host_pad_input.cpp").read_text()
        worker_branch = source.split("void pollVirtualPadInput() {", 1)[1]
        worker_branch = worker_branch.split("    }\n    drakengard::testMenuUpdateInput()", 1)[0]
        self.assertIn("testMenuApplyMainUiActions()", worker_branch)
        self.assertNotIn("testMenuBindingCaptureActive()", worker_branch)
        self.assertNotIn("hostPlatformInputSample", worker_branch)
        worker = source.split("void inputWorkerMain() {", 1)[1].split("\nvoid startHostInputThread()", 1)[0]
        start = source.split("void startHostInputThread() {", 1)[1].split("\nvoid stopHostInputThread()", 1)[0]
        self.assertIn("const bool virtualPadEnabled=std::getenv(\"DRAKENGARD_VIRTUAL_PAD\")!=nullptr;", worker)
        self.assertIn("if (virtualPadEnabled && commandPath)", worker)
        self.assertIn("else if (virtualPadEnabled)", worker)
        self.assertNotIn("DRAKENGARD_VIRTUAL_PAD", start)
        self.assertIn("previousKeys=physical.keyDown", worker)
        self.assertIn("previousPad=physical.padButtons", worker)
        self.assertIn("previousMouseLeft=physical.mouseLeft", worker)
        self.assertIn("mouseWheelRemainder=0.f", worker)
        self.assertIn("return workerActive.load(std::memory_order_acquire);", source)
        for fallback in ("IsKeyPressed(KEY_F8)", "IsKeyPressed(KEY_F11)",
                         "testMenuUpdateInput()", "perfOverlayHandleInput()"):
            self.assertIn(fallback, source)
        fallback = source.split("void pollVirtualPadInput() {", 1)[1]
        fallback = fallback.split("\n}\n", 1)[0]
        update = fallback.index("testMenuUpdateInput()")
        capture = fallback.index("testMenuBindingCaptureActive()")
        self.assertLess(update, capture)
        self.assertEqual(fallback.count("testMenuBindingCaptureActive()"), 1)
        self.assertIn("!captureNow && drakengard::gsFieldHotkeyEnabled()", fallback)
        self.assertIn("!captureNow && !IsWindowState(FLAG_WINDOW_HIDDEN)", fallback)
        self.assertIn("if (!captureNow) drakengard::perfOverlayHandleInput();", fallback)
        profile_copy = fallback.index("profile=controlSettings.activeProfile()")
        self.assertIn("std::lock_guard lock(controlSettingsMutex);", fallback[:profile_copy])
        self.assertNotIn("controlSettings.activeProfile()", fallback[profile_copy + len("profile=controlSettings.activeProfile()"):])
        self.assertIn("physicalControlsReleased(profile)", fallback)
        self.assertIn("mapInput(profile,raw)", fallback)
        platform = (ROOT / "native/runner/host_arrow_input.cpp").read_text()
        self.assertIn("if(!(input.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE))", platform)
        self.assertIn("if(input.data.mouse.usButtonFlags&RI_MOUSE_WHEEL)", platform)
        self.assertIn("int mouseWheel{}", (ROOT / "native/runner/test_menu.h").read_text())


if __name__ == "__main__":
    unittest.main()
