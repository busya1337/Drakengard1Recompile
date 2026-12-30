import json
from contextlib import redirect_stderr, redirect_stdout
import io
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from scripts import make_build_kit
from scripts.make_build_kit import copy_tree, create_kit, main, tree_digest, verify_kit


class BuildKitTests(unittest.TestCase):
    def setUp(self):
        if not shutil.which("git"):
            self.skipTest("git unavailable")
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.source = self.root / "source-root"
        (self.source / "scripts").mkdir(parents=True)
        (self.source / "config").mkdir()
        (self.source / "native/launcher").mkdir(parents=True)
        for name in ("local_setup.py", "local_fingerprints.py", "prepare_pal.py",
                     "translate_pal.py", "build_pal.py", "package_pal.py"):
            (self.source / "scripts" / name).write_text("print('ok')\n")
        (self.source / "config/profile.json").write_text('{"schema":1}\n')
        (self.source / "config/Drakengard.ini").write_text(
            (Path(__file__).resolve().parents[1] / "config/Drakengard.ini").read_text(encoding="utf-8"))
        (self.source / "native/launcher/main.cpp").write_text("// public\n")
        (self.source / "LICENSE").write_text("license\n")
        for directory in ("work", "generated", "tools", "build", "out"):
            (self.source / directory).mkdir()
            (self.source / directory / "private.txt").write_text("private\n")
        self.git_commit(self.source)
        self.ps2 = self.root / "ps2recomp"
        self.ps2.mkdir()
        (self.ps2 / "LICENSE").write_text("tool license\n")
        self.ps2_commit = self.git_commit(self.ps2)
        self.raylib = self.root / "raylib"
        (self.raylib / "src").mkdir(parents=True)
        (self.raylib / "CMakeLists.txt").write_text("project(raylib)\n")
        self.launcher = self.root / "launcher"
        self.launcher.mkdir()
        executable = self.launcher / "DrakengardLauncher"
        executable.write_text("launcher")
        executable.chmod(0o755)
        self.recompiler = self.root / "recompiler"
        self.recompiler.write_text("recompiler")
        self.recompiler.chmod(0o755)
        self.out = self.root / "kit"

    def tearDown(self):
        self.temp.cleanup()

    def build(self, **kwargs):
        with patch.object(make_build_kit, "TOOL_COMMIT", self.ps2_commit):
            return create_kit(self.out, "linux-x64", self.recompiler, self.raylib, self.launcher,
                              self.ps2, source_root=self.source, **kwargs)

    @staticmethod
    def git_commit(root):
        def git(*args):
            return subprocess.check_output(["git", "-C", str(root), *args], stderr=subprocess.DEVNULL)
        git("init", "-q")
        git("config", "user.email", "test@example.com")
        git("config", "user.name", "Test")
        git("add", "-A")
        git("commit", "-qm", "fixture")
        return git("rev-parse", "HEAD").decode().strip()

    def verify(self):
        with patch.object(make_build_kit, "TOOL_COMMIT", self.ps2_commit):
            return verify_kit(self.out)

    def test_build_verifies_and_filters_private_source(self):
        manifest = self.build()
        self.assertEqual(self.verify(), manifest)
        self.assertTrue((self.out / "source/scripts/build_pal.py").is_file())
        self.assertTrue((self.out / "source/config/Drakengard.ini").is_file())
        self.assertFalse((self.out / "source/work").exists())
        self.assertFalse((self.out / "source/generated").exists())

    def test_launcher_runtime_state_is_ignored_but_binary_remains_hashed(self):
        self.build()
        launcher = self.out / "launcher"
        for directory in ("config", "data", "logs", "saves", "mc0", "mc1"):
            (launcher / directory).mkdir()
        (launcher / "config/Drakengard.ini").write_text("runtime\n")
        (launcher / "data/boot.elf").write_bytes(b"runtime")
        (launcher / "logs/launcher.log").write_text("runtime\n")
        (launcher / "DrakengardLauncher_1.log").write_text("runtime\n")
        (launcher / "shader.dxvk-cache").write_bytes(b"runtime")
        self.verify()

        executable = launcher / "DrakengardLauncher"
        executable.write_text("tampered")
        with self.assertRaisesRegex(ValueError, "Tree hash mismatch"):
            self.verify()

    def test_verify_cli_needs_no_assemble_arguments(self):
        self.build()
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            with patch.object(make_build_kit, "TOOL_COMMIT", self.ps2_commit):
                self.assertEqual(main(["--verify", str(self.out)]), 0)
                (self.out / "source/scripts/build_pal.py").write_text("tampered\n")
                self.assertEqual(main(["--verify", str(self.out)]), 2)

    def test_verify_detects_tampering_and_missing_tree(self):
        self.build()
        path = self.out / "source/scripts/build_pal.py"
        path.write_text("changed\n")
        with self.assertRaises(ValueError):
            self.verify()
        path.unlink()
        with self.assertRaises(ValueError):
            self.verify()

    def test_copy_preserves_safe_symlink_and_rejects_escape_before_copy(self):
        source = self.root / "tree"
        source.mkdir()
        (source / "lib.so.1").write_text("library")
        (source / "lib.so").symlink_to("lib.so.1")
        destination = self.root / "copy"
        copy_tree(source, destination)
        self.assertTrue((destination / "lib.so").is_symlink())
        self.assertEqual(tree_digest(source), tree_digest(destination))
        bad = self.root / "bad"
        bad.mkdir()
        (bad / "escape").symlink_to("../outside")
        rejected = self.root / "rejected"
        with self.assertRaises(ValueError):
            copy_tree(bad, rejected)
        self.assertFalse(rejected.exists())

    @unittest.skipIf(os.name == "nt", "chmod permissions are not meaningful on Windows")
    def test_tree_digest_ignores_modes_but_detects_content_changes(self):
        tree = self.root / "digest-tree"
        tree.mkdir()
        file = tree / "file"
        file.write_text("original")
        file.chmod(0o644)
        digest = tree_digest(tree)
        file.chmod(0o755)
        self.assertEqual(tree_digest(tree), digest)
        file.write_text("changed")
        self.assertNotEqual(tree_digest(tree), digest)

    def test_launcher_game_data_is_refused(self):
        (self.launcher / "data").mkdir()
        with self.assertRaises(ValueError):
            self.build()

    def test_manifest_rejects_escaping_path_entry(self):
        self.build()
        manifest_path = self.out / "manifest.json"
        manifest = json.loads(manifest_path.read_text())
        manifest["path_entries"] = ["../outside"]
        manifest_path.write_text(json.dumps(manifest))
        with self.assertRaises(ValueError):
            self.verify()

    def test_manifest_rejects_duplicate_tree_name(self):
        self.build()
        manifest_path = self.out / "manifest.json"
        manifest = json.loads(manifest_path.read_text())
        manifest["trees"][1]["name"] = "source"
        manifest_path.write_text(json.dumps(manifest))
        with self.assertRaises(ValueError):
            self.verify()

    def test_non_executable_toolchain_python_is_added_to_path(self):
        toolchain = self.root / "python-toolchain"
        toolchain.mkdir()
        (toolchain / "python.exe").write_bytes(b"python")
        manifest = self.build(toolchains=[toolchain])
        self.assertIn("toolchain/python-toolchain", manifest["path_entries"])

    def test_source_copies_only_clean_tracked_public_files(self):
        (self.source / "scripts/untracked.py").write_text("private\n")
        with self.assertRaisesRegex(ValueError, "clean"):
            self.build()
        (self.source / "scripts/untracked.py").unlink()
        (self.source / ".gitignore").write_text("scripts/ignored.py\n")
        git = lambda *args: subprocess.check_call(
            ["git", "-C", str(self.source), *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        git("add", ".gitignore")
        git("commit", "-qm", "ignore test file")
        (self.source / "scripts/ignored.py").write_text("private\n")
        with self.assertRaisesRegex(ValueError, "clean"):
            self.build()
        (self.source / "scripts/ignored.py").unlink()
        (self.source / "scripts/build_pal.py").write_text("changed\n")
        with self.assertRaisesRegex(ValueError, "clean"):
            self.build()

    def test_source_ignores_only_python_bytecode_caches(self):
        (self.source / ".gitignore").write_text(
            "scripts/__pycache__/\nscripts/*.pyc\nscripts/ignored.py\n")
        git = lambda *args: subprocess.check_call(
            ["git", "-C", str(self.source), *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        git("add", ".gitignore")
        git("commit", "-qm", "ignore Python caches")
        cache = self.source / "scripts/__pycache__"
        cache.mkdir()
        (cache / "x.pyc").write_bytes(b"bytecode")
        self.build()
        self.assertFalse((self.out / "source/scripts/__pycache__").exists())
        shutil.rmtree(cache)
        (self.source / "scripts/generated.pyc").write_bytes(b"bytecode")
        self.out = self.root / "kit-pyc"
        self.build()
        self.assertFalse((self.out / "source/scripts/generated.pyc").exists())
        (self.source / "scripts/generated.pyc").unlink()
        (self.source / "scripts/ignored.py").write_text("private\n")
        self.out = self.root / "kit-ignored"
        with self.assertRaisesRegex(ValueError, "clean"):
            self.build()

    def test_ps2recomp_must_be_pinned_clean_git_checkout(self):
        (self.ps2 / "dirty").write_text("dirty\n")
        with self.assertRaisesRegex(ValueError, "clean"):
            self.build()
        (self.ps2 / "dirty").unlink()
        self.out = self.root / "wrong-commit-kit"
        with patch.object(make_build_kit, "TOOL_COMMIT", "0" * 40):
            with self.assertRaisesRegex(ValueError, "pinned commit"):
                create_kit(self.out, "linux-x64", self.recompiler, self.raylib, self.launcher,
                           self.ps2, source_root=self.source)

    def test_ps2recomp_copies_tracked_files_only(self):
        (self.ps2 / ".gitignore").write_text("generated.cpp\n")
        (self.ps2 / "generated.cpp").write_text("generated code\n")
        git = lambda *args: subprocess.check_call(
            ["git", "-C", str(self.ps2), *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        git("add", ".gitignore")
        git("commit", "-qm", "ignore generated code")
        self.ps2_commit = subprocess.check_output(
            ["git", "-C", str(self.ps2), "rev-parse", "HEAD"]).decode().strip()
        self.assertEqual(subprocess.check_output(
            ["git", "-C", str(self.ps2), "check-ignore", "generated.cpp"]).decode().strip(), "generated.cpp")
        manifest = self.build()
        self.assertTrue((self.out / "ps2recomp/LICENSE").is_file())
        self.assertFalse((self.out / "ps2recomp/generated.cpp").exists())
        entry = next(tree for tree in manifest["trees"] if tree["name"] == "ps2recomp")
        self.assertEqual(entry["sha256"], tree_digest(self.out / "ps2recomp"))
        self.assertEqual(self.verify(), manifest)

    def test_forbidden_nested_launcher_content_is_rejected(self):
        (self.launcher / "plugins/config").mkdir(parents=True)
        with self.assertRaises(ValueError):
            self.build()
        (self.launcher / "plugins/config").rmdir()
        (self.launcher / "plugins").rmdir()
        (self.launcher / "nested.log").write_text("private\n")
        with self.assertRaises(ValueError):
            self.build()

    def test_launcher_preserves_safe_library_symlinks(self):
        (self.launcher / "lib").mkdir()
        (self.launcher / "lib/libQt.so.1").write_text("library\n")
        (self.launcher / "lib/libQt.so").symlink_to("libQt.so.1")
        self.build()
        self.assertTrue((self.out / "launcher/lib/libQt.so").is_symlink())

    def test_path_entries_must_be_contained_by_toolchain(self):
        toolchain = self.root / "python-toolchain"
        toolchain.mkdir()
        (toolchain / "bin").mkdir()
        (toolchain / "bin/cmake").write_text("cmake")
        (toolchain / "python").write_text("python")
        with self.assertRaisesRegex(ValueError, "PATH entry"):
            self.build(toolchains=[toolchain], path_entries=["source/scripts"])
        self.out = self.root / "kit-valid"
        manifest = self.build(toolchains=[toolchain], path_entries=["toolchain/python-toolchain/bin"])
        self.assertIn("toolchain/python-toolchain/bin", manifest["path_entries"])
        for unsafe in (r"toolchain\python-toolchain", r"C:\tools"):
            with self.assertRaises(ValueError):
                make_build_kit.safe_relpath(self.out, unsafe)

    def test_path_entry_symlink_escape_is_rejected(self):
        toolchain = self.root / "python-toolchain"
        toolchain.mkdir()
        (toolchain / "escape").symlink_to(self.root, target_is_directory=True)
        with self.assertRaises(ValueError):
            self.build(toolchains=[toolchain], path_entries=["toolchain/python-toolchain/escape"])

    def test_verifier_rejects_path_entry_outside_toolchain(self):
        self.build()
        manifest_path = self.out / "manifest.json"
        manifest = json.loads(manifest_path.read_text())
        manifest["path_entries"] = ["source/scripts"]
        manifest_path.write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError, "PATH directory"):
            self.verify()


if __name__ == "__main__":
    unittest.main()
