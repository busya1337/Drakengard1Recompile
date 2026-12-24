import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
OVERLAY = ROOT / "native/runner/cmake/iop_subsystem.cmake"
UPSTREAM = ROOT / "tools/ps2recomp/ps2xIOP/src/iop_subsystem.cpp"


class OverlayContractTests(unittest.TestCase):
    def test_overlay_contract(self):
        source = OVERLAY.read_text(encoding="utf-8")
        self.assertEqual(source.count("function(drakengard_configure_hle_iop_subsystem"), 1)
        self.assertIn("drakengard_replace_pinned", source)
        self.assertIn("file(CONFIGURE", source)
        self.assertNotIn("file(WRITE", source)
        self.assertIn('"emulator."', source)
        self.assertIn('"IopEmulator"', source)
        self.assertIn("set_property(TARGET ps2_iop PROPERTY SOURCES", source)
        self.assertNotIn('file(WRITE "${iop', source)

    @unittest.skipUnless(UPSTREAM.exists(), "upstream source is not present in public preparation checkout")
    @unittest.skipUnless(shutil.which("cmake"), "cmake is unavailable")
    def test_real_upstream_anchors(self):
        with tempfile.TemporaryDirectory() as temp:
            output = pathlib.Path(temp) / "patched.cpp"
            script = pathlib.Path(temp) / "check.cmake"
            script.write_text(
                f'include("{OVERLAY.as_posix()}")\n'
                f'drakengard_patch_hle_iop_subsystem_source("{UPSTREAM.as_posix()}" "{output.as_posix()}")\n',
                encoding="utf-8",
            )
            result = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            code = output.read_text(encoding="utf-8")
            self.assertNotIn("emulator.", code)
            self.assertNotIn("IopEmulator", code)
            self.assertIn("moduleManager.loadHle", code)
            self.assertIn("NativeIopRam", code)


if __name__ == "__main__":
    unittest.main()
