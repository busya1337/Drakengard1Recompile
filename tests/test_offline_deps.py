"""Offline dependency patch and build mode validation."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import build_pal
import package_pal
from offline_deps import patch_offline_ffmpeg
from intake import fingerprint


FFMPEG_BLOCK = '''    set(FFMPEG_PREFIX_DIR "${CMAKE_BINARY_DIR}/ThirdParty/ffmpeg-prefix")
    set(FFMPEG_SOURCE_DIR "${FFMPEG_PREFIX_DIR}/src/ffmpeg_external")
    set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
    set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
    set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")

    ExternalProject_Add(ffmpeg_external
        URL "${FFMPEG_PREBUILT_URL}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${FFMPEG_PREFIX_DIR}"
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS
        "${FFMPEG_LIB_DIR}/avcodec.lib"
        "${FFMPEG_LIB_DIR}/avformat.lib"
        "${FFMPEG_LIB_DIR}/avutil.lib"
        "${FFMPEG_LIB_DIR}/swresample.lib"
        "${FFMPEG_LIB_DIR}/swscale.lib"
    )
'''


class OfflineDependencyTests(unittest.TestCase):
    def test_patch_is_targeted_and_idempotent(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cmake = root / "ps2xRuntime/CMakeLists.txt"
            cmake.parent.mkdir()
            cmake.write_text("before\n" + FFMPEG_BLOCK + "after\n", encoding="utf-8")
            patch_offline_ffmpeg(root)
            first = cmake.read_text(encoding="utf-8")
            patch_offline_ffmpeg(root)
            self.assertEqual(cmake.read_text(encoding="utf-8"), first)
            self.assertIn("# DRAKENGARD_OFFLINE_FFMPEG", first)
            self.assertIn("PS2X_OFFLINE_FFMPEG_DIR", first)
            self.assertIn("add_custom_target(ffmpeg_external)", first)
            self.assertTrue(first.startswith("before\n"))
            self.assertTrue(first.endswith("after\n"))

    def test_unrecognized_source_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cmake = root / "ps2xRuntime/CMakeLists.txt"
            cmake.parent.mkdir()
            cmake.write_text(FFMPEG_BLOCK.replace("ffmpeg_external", "other"), encoding="utf-8")
            with self.assertRaises(ValueError):
                patch_offline_ffmpeg(root)

    def test_offline_requires_dependency_directory_and_packaged_tool(self):
        with patch.object(sys, "argv", ["build_pal.py", "iso", "--offline"]):
            with self.assertRaises(SystemExit) as error:
                build_pal.main()
            self.assertEqual(error.exception.code, 2)

    def test_package_rejects_wrong_iso_before_output_creation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            iso = root / "game.iso"
            iso.write_bytes(b"iso")
            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "fingerprint", return_value={"sha256": "bad"}), \
                    patch.object(package_pal, "expected", return_value="expected"), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(root / "out")]):
                with self.assertRaises(SystemExit) as error:
                    package_pal.main()
            self.assertEqual(error.exception.code, 2)
            self.assertFalse((root / "out").exists())

    def test_package_refuses_symlinked_data_destination(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            iso = root / "game.iso"
            iso.write_bytes(b"iso")
            runner = root / "runner"
            runner.write_bytes(b"runner")
            output = root / "out"
            output.mkdir()
            victim = root / "victim"
            victim.write_bytes(b"keep")
            (output / "data").symlink_to(victim)
            with patch.object(package_pal, "ROOT", root), \
                    patch.object(package_pal, "runner_executable", return_value=runner), \
                    patch.object(package_pal, "fingerprint", return_value=fingerprint(iso)), \
                    patch.object(package_pal, "expected", return_value=fingerprint(iso)["sha256"]), \
                    patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(output)]):
                with self.assertRaises(SystemExit) as error:
                    package_pal.main()
            self.assertEqual(error.exception.code, 2)
            self.assertEqual(victim.read_bytes(), b"keep")


if __name__ == "__main__":
    unittest.main()
