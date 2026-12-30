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
        self.assertIn("perfOverlayHandleInput", (ROOT / "native/runner/perf_overlay.h").read_text(encoding="utf-8"))
        self.assertNotIn("if(IsKeyPressed(KEY_F9)", (ROOT / "native/runner/perf_overlay.h").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
