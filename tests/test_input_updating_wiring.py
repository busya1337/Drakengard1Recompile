import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class InputUpdatingWiringTests(unittest.TestCase):
    def test_presentation_and_input_pump_wiring(self):
        dispatch = (ROOT / "native/runner/cmake/dispatch.cmake").read_text(encoding="utf-8")
        overlay = (ROOT / "native/runner/overlay.cmake").read_text(encoding="utf-8")
        self.assertIn("WindowPresentation presentation", dispatch)
        self.assertIn("presentation.start()", dispatch)
        self.assertIn("presentation.pollCompletion(completed)", dispatch)
        self.assertIn("testMenuUpdateInput()", dispatch)
        self.assertIn("perfOverlayHandleInput()", dispatch)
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
        self.assertIn("menuInputMode.store(mode,std::memory_order_release)", worker_branch)
        self.assertNotIn("hostPlatformInputSample", worker_branch)


if __name__ == "__main__":
    unittest.main()
