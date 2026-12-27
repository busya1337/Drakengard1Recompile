import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class PerfOverlayWiringTests(unittest.TestCase):
    def test_runtime_hooks_and_docs_are_wired(self):
        dispatch = (ROOT / "native/runner/cmake/dispatch.cmake").read_text()
        presenter = (ROOT / "native/runner/gs_live_presenter.h").read_text()
        main = (ROOT / "native/runner/main.cpp").read_text()
        readme = (ROOT / "README.md").read_text()
        for hook in ("perfOverlayBeginFrame", "perfOverlayEndUpload", "perfOverlayBeginDraw",
                     "perfOverlayEndDraw", "perfOverlayBeginPresent"):
            self.assertIn(hook, dispatch)
        self.assertIn("perfOverlayObservePresented(tickToCount)", presenter)
        self.assertIn("liveFpsOverlayHidden().load(std::memory_order_relaxed)", presenter)
        self.assertIn("perfOverlayDraw();", presenter)
        overlay = (ROOT / "native/runner/perf_overlay.h").read_text()
        bars = (ROOT / "native/runner/perf_bars.h").read_text()
        self.assertIn("perfBarWidth(", overlay)
        self.assertIn("perfBarScales(s)", overlay)
        self.assertIn("perfBarColor(kind)", overlay)
        self.assertIn("enum class PerfBarKind", bars)
        for kind in ("Fps", "FrameTotal", "UiDraw", "Present", "Other"):
            self.assertIn(kind, bars)
        self.assertIn("frameMilliseconds", bars)
        self.assertIn("framePhaseMilliseconds", bars)
        self.assertIn("scales.framePhaseMilliseconds", overlay)
        self.assertIn("scales.fps", overlay)
        self.assertIn("m.fps", bars)
        self.assertNotIn("perfBarUnit(", bars)
        self.assertIn("lifetime GPU maximum is excluded", readme)
        self.assertIn("frame-total scale", readme)
        self.assertIn("configurePerfOverlay(config.perfOverlay)", main)
        self.assertIn("[Graphics] perf_overlay", readme)


if __name__ == "__main__":
    unittest.main()
