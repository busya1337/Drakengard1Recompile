import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class PerfOverlayWiringTests(unittest.TestCase):
    def test_runtime_hooks_and_docs_are_wired(self):
        dispatch = (ROOT / "native/runner/cmake/dispatch.cmake").read_text(encoding="utf-8")
        presenter = (ROOT / "native/runner/gs_live_presenter.h").read_text(encoding="utf-8")
        main = (ROOT / "native/runner/main.cpp").read_text(encoding="utf-8")
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        overlay = (ROOT / "native/runner/perf_overlay.h").read_text(encoding="utf-8")
        for hook in ("perfOverlayBeginFrame", "perfOverlayEndUpload", "perfOverlayBeginDraw",
                     "perfOverlayEndDraw", "perfOverlayBeginPresent"):
            self.assertIn(hook, dispatch)
        self.assertIn("perfOverlayObservePresented(tickToCount,presentedAtNs,timing)", presenter)
        self.assertIn("perfOverlayToggleFromMain()", overlay)
        self.assertIn("perfOverlayTakeFrameTiming()", overlay)
        self.assertIn("liveFpsOverlayHidden().load(std::memory_order_relaxed)", presenter)
        self.assertIn("perfOverlayDraw();", presenter)
        bars = (ROOT / "native/runner/perf_bars.h").read_text(encoding="utf-8")
        self.assertIn("perfBarWidth(", overlay)
        self.assertIn("perfBarScales(s)", overlay)
        self.assertEqual(overlay.count("perfBarScales(s)"), 1)
        self.assertIn("perfBarColor(kind)", overlay)
        self.assertNotIn("graphValues()", overlay)
        self.assertNotIn("Color{28,32,38,220}", overlay)
        self.assertIn("enum class PerfBarKind", bars)
        for kind in ("Fps", "FrameTotal", "UiDraw", "Present", "Other"):
            self.assertIn(kind, bars)
        self.assertIn("frameMilliseconds", bars)
        self.assertIn("framePhaseMilliseconds", bars)
        self.assertIn("scales.framePhaseMilliseconds", overlay)
        self.assertIn("scales.fps", overlay)
        self.assertIn("m.fps", bars)
        self.assertIn("hostControlKeyBound", overlay)
        self.assertIn("hostControlKeyBound", (ROOT / "native/runner/host_pad_input.cpp").read_text(encoding="utf-8"))
        self.assertNotIn("perfBarUnit(", bars)
        self.assertIn("lifetime GPU maximum is excluded", readme)
        self.assertIn("frame-total scale", readme)
        self.assertIn("configurePerfOverlay(config.perfOverlay)", main)
        self.assertIn("[Graphics] perf_overlay", readme)


if __name__ == "__main__":
    unittest.main()
