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
        self.assertIn("configurePerfOverlay(config.perfOverlay)", main)
        self.assertIn("[Graphics] perf_overlay", readme)


if __name__ == "__main__":
    unittest.main()
