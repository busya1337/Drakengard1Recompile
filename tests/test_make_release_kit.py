import hashlib
import io
import os
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import make_release_kit as release


class ReleaseKitTests(unittest.TestCase):
    def test_absolute_args_normalizes_relative_paths_without_resolving_symlinks(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "link").symlink_to(root, target_is_directory=True)
            previous = Path.cwd()
            try:
                os.chdir(root)
                args = type("Args", (), {
                    "out": Path("out"), "work": Path("work"), "cache": Path("cache"),
                    "source_root": Path("link/source"), "ps2recomp": Path("recomp"),
                    "raylib": Path("raylib"), "launcher": Path("launcher"),
                    "recompiler": Path("recompiler"),
                })()
                release._absolute_args(args)
            finally:
                os.chdir(previous)
            for name in ("out", "work", "cache", "source_root", "ps2recomp",
                         "raylib", "launcher", "recompiler"):
                self.assertTrue(getattr(args, name).is_absolute())
            self.assertEqual(args.source_root, root / "link/source")

    def test_safe_extract_zip_rejects_unsafe_names_and_links(self):
        cases = ("../evil", "/abs", "C:\\evil")
        for name in cases:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as temp:
                archive = Path(temp) / "bad.zip"
                with zipfile.ZipFile(archive, "w") as stream:
                    stream.writestr(name, "bad")
                with self.assertRaises(ValueError):
                    release.safe_extract_zip(archive, Path(temp) / "out")

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            archive, dest = root / "backslash.zip", root / "out"
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr("folder\\evil", "bad")
            try:
                release.safe_extract_zip(archive, dest)
            except ValueError:
                pass
            else:
                self.assertEqual((dest / "folder" / "evil").read_text(), "bad")
                self.assertFalse((root / "evil").exists())

        with tempfile.TemporaryDirectory() as temp:
            archive = Path(temp) / "link.zip"
            info = zipfile.ZipInfo("link")
            info.create_system = 3
            info.external_attr = (0o120777 << 16)
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr(info, "../evil")
            with self.assertRaises(ValueError):
                release.safe_extract_zip(archive, Path(temp) / "out")

    def test_safe_extract_zip_accepts_nested_files(self):
        with tempfile.TemporaryDirectory() as temp:
            archive, dest = Path(temp) / "ok.zip", Path(temp) / "out"
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr("nested/file.txt", "ok")
            release.safe_extract_zip(archive, dest)
            self.assertEqual((dest / "nested/file.txt").read_text(), "ok")

    def test_asset_cache_hashes_existing_and_downloaded_assets(self):
        data = b"small test asset"
        digest = hashlib.sha256(data).hexdigest()
        assets = {"tiny": {"filename": "tiny.bin", "url": "https://example.invalid/tiny",
                           "sha256": digest}}
        with tempfile.TemporaryDirectory() as temp:
            cache = Path(temp)
            (cache / "tiny.bin").write_bytes(data)
            self.assertEqual(release.ensure_asset("tiny", cache, assets), cache / "tiny.bin")
            (cache / "tiny.bin").write_bytes(b"wrong")
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                release.ensure_asset("tiny", cache, assets)
            (cache / "tiny.bin").unlink()
            response = io.BytesIO(data)
            with patch.object(release.shutil, "which", return_value=None), \
                    patch.object(release.urllib.request, "urlopen", return_value=response) as urlopen:
                self.assertEqual(release.ensure_asset("tiny", cache, assets).read_bytes(), data)
            urlopen.assert_called_once_with(assets["tiny"]["url"], timeout=120)
            self.assertFalse((cache / "tiny.bin.part").exists())
            (cache / "tiny.bin").unlink()
            with patch.object(release.shutil, "which", return_value=None), \
                    patch.object(release.urllib.request, "urlopen", return_value=io.BytesIO(b"bad")):
                with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                    release.ensure_asset("tiny", cache, assets)
            self.assertFalse((cache / "tiny.bin.part").exists())

    def test_asset_download_uses_curl_and_cleans_failed_partial(self):
        data = b"curl test asset"
        digest = hashlib.sha256(data).hexdigest()
        assets = {"tiny": {"filename": "tiny.bin", "url": "https://example.invalid/tiny",
                           "sha256": digest}}
        with tempfile.TemporaryDirectory() as temp:
            cache = Path(temp)
            part = cache / "tiny.bin.part"

            def download(command, **kwargs):
                part.write_bytes(data)
                self.assertEqual(command, [
                    "/usr/bin/curl", "-fL", "--retry", "5", "--retry-delay", "2",
                    "--connect-timeout", "30", "--max-time", "900",
                    "-o", str(part), assets["tiny"]["url"],
                ])
                self.assertTrue(kwargs["capture_output"])
                self.assertTrue(kwargs["text"])
                return type("Result", (), {"returncode": 0, "stderr": ""})()

            with patch.object(release.shutil, "which", return_value="/usr/bin/curl"), \
                    patch.object(release.subprocess, "run", side_effect=download):
                self.assertEqual(release.ensure_asset("tiny", cache, assets).read_bytes(), data)
            self.assertFalse(part.exists())

            (cache / "tiny.bin").unlink()
            with patch.object(release.shutil, "which", return_value="curl"), \
                    patch.object(release.subprocess, "run", return_value=type(
                        "Result", (), {"returncode": 28, "stderr": "timed out"}
                    )()):
                with self.assertRaisesRegex(ValueError, "exit 28.*timed out"):
                    release.ensure_asset("tiny", cache, assets)
            self.assertFalse(part.exists())

    def test_version_sanitization_and_default(self):
        self.assertEqual(release.release_version("release / beta"), "release---beta")
        self.assertEqual(release.release_version(environ={
            "GITHUB_REF_NAME": "v1.2", "GITHUB_SHA": "abcdef012345",
        }), "v1.2-abcdef0")
        self.assertEqual(release.release_version(environ={}), "local")
        with self.assertRaisesRegex(ValueError, "must not be empty"):
            release.release_version("")

    def test_setup_cmd_is_crlf_and_forwards_arguments_and_exit_code(self):
        command = release.setup_script()
        self.assertEqual(command.replace(b"\r\n", b"" ).count(b"\n"), 0)
        text = command.decode("ascii")
        for expected in ('"%~dp0toolchain\\python\\python.exe"',
                         'set "PYTHONDONTWRITEBYTECODE=1"', "%*", "exit /b %ERRORLEVEL%"):
            self.assertIn(expected, text)

    def test_zip_kit_and_checksum(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            kit = root / "kit"
            (kit / "b").mkdir(parents=True)
            (kit / "b" / "two.txt").write_text("2")
            (kit / "one.txt").write_text("1")
            archive = release.zip_kit(kit, root / "out" / "kit.zip")
            sums = release.write_checksum(archive)
            with zipfile.ZipFile(archive) as stream:
                self.assertEqual(stream.namelist(), ["one.txt", "b/two.txt"])
            self.assertEqual(sums.read_text(), f"{hashlib.sha256(archive.read_bytes()).hexdigest()}  kit.zip\n")


if __name__ == "__main__":
    unittest.main()
