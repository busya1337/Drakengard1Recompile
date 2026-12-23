import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import local_setup
import make_build_kit
import offline_deps


def digest(data):
    return hashlib.sha256(data).hexdigest()


class LocalSetupTests(unittest.TestCase):
    def setUp(self):
        self.target = local_setup._host_target()
        self.windows = self.target == "windows-x64"
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.data = {
            "iso": b"fake iso",
            "bios": b"fake bios",
            "mec": b"mec",
            "boot_plan": b"boot plan",
            "hardware_state": b"hardware state",
        }
        self.profile = {
            "schema": 1, "profile": "SLES-52322-1.01",
            "input_sizes": {"iso": len(self.data["iso"]), "mec": len(self.data["mec"])},
            "sha256": {name: digest(self.data.get(name, (name + " content").encode()))
                       for name in ("iso", "elf", "bios", "bios_kernel", "bios_image",
                                    "kernel_image", "boot_plan", "hardware_state", "mec")},
        }
        self.source = self.base / "source"
        (self.source / "config").mkdir(parents=True)
        (self.source / "config/profile.json").write_text(json.dumps(self.profile), encoding="utf-8")
        scripts = self.source / "scripts"
        scripts.mkdir()
        (scripts / "local_setup.py").write_text("pass\n", encoding="utf-8")
        (scripts / "local_fingerprints.py").write_text("pass\n", encoding="utf-8")
        (scripts / "prepare_pal.py").write_text("pass\n", encoding="utf-8")
        (scripts / "translate_pal.py").write_text(
            "from pathlib import Path\n"
            "import sys\n"
            "recompiler = Path('build/ps2recomp-tools/ps2xRecomp/ps2_recomp.exe' if "
            "sys.platform == 'win32' else 'build/linux/ps2recomp-tools/ps2xRecomp/ps2_recomp')\n"
            "if not recompiler.is_file() or recompiler.read_bytes() != b'recompiler': sys.exit(1)\n"
            "Path('translate-sentinel').write_text('ok')\n", encoding="utf-8")
        (scripts / "build_pal.py").write_text(
            "import os,sys\n"
            "if os.environ.get('PYTHONDONTWRITEBYTECODE') != '1': sys.exit(2)\n"
            "from pathlib import Path\n"
            "Path('bytecode-env-sentinel').write_text('ok')\n"
            "sys.exit(1 if os.environ.get('FAIL_BUILD') else 0)\n", encoding="utf-8")
        package = """import argparse,hashlib,json,os
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument('--out',required=True)
p.add_argument('--clang-bin')
p.add_argument('iso')
a=p.parse_args()
out=Path(a.out); (out/'data').mkdir(parents=True)
(out/'volume.txt').write_text('10')
(out/'gs-live-scale.txt').write_text('1')
runner=out/('Drakengard.exe' if os.name=='nt' else 'Drakengard')
runner.write_bytes(b'runner'); runner.chmod(0o755)
profile=json.loads((Path(__file__).resolve().parents[1]/'config/profile.json').read_text())
for name,key in [('boot-plan.bin','boot_plan'),('hardware-state.bin','hardware_state'),('Europe.bin','bios'),('Europe.mec','mec')]:
 data=({'boot-plan.bin':b'boot plan','hardware-state.bin':b'hardware state','Europe.bin':b'fake bios','Europe.mec':b'mec'}[name])
 if os.environ.get('BAD_PACKAGE') and name=='boot-plan.bin': data=b'bad'
 (out/'data'/name).write_bytes(data)
h=profile['sha256']
(out/'Drakengard.ini').write_text('\\n'.join(['data/boot.elf','','',h['boot_plan'],'',h['hardware_state'],'',h['bios'],'',h['mec']])+'\\n')
        """
        (scripts / "package_pal.py").write_text(package, encoding="utf-8")
        subprocess.run(["git", "init", "-q", str(self.source)], check=True)
        subprocess.run(["git", "-C", str(self.source), "add", "."], check=True)
        subprocess.run(["git", "-C", str(self.source), "-c", "user.name=Test",
                        "-c", "user.email=test@example.invalid", "commit", "-qm", "fixture"], check=True)
        self.ps2 = self.base / "ps2recomp"
        self.ps2.mkdir()
        (self.ps2 / "CMakeLists.txt").write_text("project(fake)\n", encoding="utf-8")
        subprocess.run(["git", "init", "-q", str(self.ps2)], check=True)
        subprocess.run(["git", "-C", str(self.ps2), "add", "."], check=True)
        self.raylib = self.base / "raylib"
        (self.raylib / "src").mkdir(parents=True)
        (self.raylib / "CMakeLists.txt").write_text("project(fake)\n", encoding="utf-8")
        self.launcher = self.base / "launcher"
        (self.launcher / "lib").mkdir(parents=True)
        launcher_bin = self.launcher / ("DrakengardLauncher.exe" if self.windows else "DrakengardLauncher")
        launcher_bin.write_bytes(b"launcher")
        launcher_bin.chmod(0o755)
        (self.launcher / "lib/libX.so").write_bytes(b"lib")
        try:
            (self.launcher / "lib/link.so").symlink_to("libX.so")
        except OSError:
            pass
        self.recompiler = self.base / ("recompiler.exe" if self.windows else "recompiler")
        self.recompiler.write_bytes(b"recompiler")
        self.ffmpeg = None
        if self.windows:
            self.ffmpeg = self.base / "ffmpeg"
            (self.ffmpeg / "include").mkdir(parents=True)
            (self.ffmpeg / "bin").mkdir()
            (self.ffmpeg / "bin/avcodec.lib").write_bytes(b"ffmpeg")
        self.kit = self.base / "kit"
        with mock.patch.object(make_build_kit, "_check_ps2recomp"):
            make_build_kit.create_kit(self.kit, self.target, self.recompiler, self.raylib,
                                      self.launcher, self.ps2, self.ffmpeg, source_root=self.source)
        self.iso = self._input("iso")
        self.bios = self._input("bios")
        self.mec = self._input("mec")
        self.install = self.base / "install"
        self.workspace = self.base / "workspace"
        self.tools = self.base / "tools"
        self.tools.mkdir()
        (self.tools / ("clang++.exe" if self.windows else "clang++")).write_text("")

    def tearDown(self):
        self.temp.cleanup()

    def _input(self, name):
        path = self.base / name
        path.write_bytes(self.data[name])
        return path

    def test_direct_help_does_not_write_bytecode_into_script_tree(self):
        scripts = self.base / "bundled-kit/scripts"
        scripts.mkdir(parents=True)
        copied_setup = scripts / "local_setup.py"
        copied_setup.write_bytes((ROOT / "scripts/local_setup.py").read_bytes())
        imports = self.base / "imports"
        imports.mkdir()
        (imports / "make_build_kit.py").write_text("", encoding="utf-8")
        (imports / "check_public_tree.py").write_text("def allowed_path(path): return True\n",
                                                       encoding="utf-8")
        (imports / "offline_deps.py").write_text("def patch_offline_ffmpeg(*args): pass\n",
                                                  encoding="utf-8")
        env = os.environ.copy()
        env.pop("PYTHONDONTWRITEBYTECODE", None)
        env["PYTHONPATH"] = str(imports)
        result = subprocess.run([sys.executable, str(copied_setup), "--help"],
                                text=True, capture_output=True, env=env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((scripts / "__pycache__").exists())
        self.assertFalse((imports / "__pycache__").exists())

    def run_setup(self, *extra, env=None):
        command = [sys.executable, str(ROOT / "scripts/local_setup.py"), "--kit", str(self.kit),
                   "--iso", str(self.iso), "--bios", str(self.bios), "--mec", str(self.mec),
                   "--install-dir", str(self.install), "--workspace", str(self.workspace), *map(str, extra)]
        process_env = {**os.environ, **(env or {})}
        process_env["PATH"] = str(self.tools) + os.pathsep + process_env.get("PATH", "")
        result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True, env=process_env)
        events = [json.loads(line) for line in result.stdout.splitlines()]
        return result, events

    def test_input_validation_and_cli_failure_is_non_destructive(self):
        profile_path = self.source / "config/profile.json"
        profile = local_setup.load_profile(profile_path)
        self.assertEqual(local_setup.verify_inputs(profile, self.iso, self.bios, self.mec)["iso"],
                         digest(self.data["iso"]))
        for path in (self.iso, self.bios, self.mec):
            original = path.read_bytes()
            path.write_bytes(b"wrong")
            with self.assertRaises(local_setup.SetupError):
                local_setup.verify_inputs(profile, self.iso, self.bios, self.mec)
            path.write_bytes(original)
        directory = self.base / "directory-input"
        directory.mkdir()
        with self.assertRaises(local_setup.SetupError):
            local_setup.verify_inputs(profile, directory, self.bios, self.mec)
        if hasattr(os, "symlink"):
            alias = self.base / "iso-link"
            try:
                alias.symlink_to(self.iso)
            except OSError:
                alias = None
            if alias is not None:
                with self.subTest(symlink="absolute"):
                    with self.assertRaises(local_setup.SetupError):
                        local_setup.verify_inputs(profile, alias, self.bios, self.mec)
                old_cwd = Path.cwd()
                try:
                    os.chdir(self.base)
                    with self.assertRaises(local_setup.SetupError):
                        local_setup.verify_inputs(profile, Path("iso-link"), self.bios, self.mec)
                finally:
                    os.chdir(old_cwd)
        self.iso.write_bytes(b"")
        result, events = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(events[-1]["event"], "end")
        self.assertEqual(events[-1]["status"], "failed")
        self.assertFalse(self.install.exists())
        self.assertFalse(self.workspace.exists())

    def test_kit_setup_warm_cache_and_preserves_user_files(self):
        self.install.mkdir()
        (self.install / "saves").mkdir()
        (self.install / "saves/card.bin").write_bytes(b"save")
        (self.install / "config").mkdir()
        (self.install / "config/launcher.ini").write_bytes(b"user config")
        (self.install / "volume.txt").write_text("77")
        (self.install / "gs-live-scale.txt").write_text("3")
        result, events = self.run_setup()
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual([e["stage"] for e in events if e["event"] == "stage" and e["status"] == "started"],
                         ["verify-inputs", "workspace", "prepare", "translate", "build",
                          "package", "launcher", "validate", "activate"])
        self.assertEqual((self.install / "saves/card.bin").read_bytes(), b"save")
        self.assertEqual((self.install / "config/launcher.ini").read_bytes(), b"user config")
        self.assertEqual((self.install / "volume.txt").read_text(), "77")
        self.assertEqual((self.install / "gs-live-scale.txt").read_text(), "3")
        if (self.launcher / "lib/link.so").is_symlink():
            self.assertTrue((self.install / "lib/link.so").is_symlink())
        self.assertTrue(json.loads((self.workspace / "setup-state.json").read_text())["complete"])
        self.assertTrue((self.workspace / "translate-sentinel").is_file())
        self.assertEqual((self.workspace / "bytecode-env-sentinel").read_text(), "ok")
        self.assertFalse((self.base / "install.setup.lock").exists())
        self.assertEqual(self.iso.read_bytes(), self.data["iso"])
        self.assertFalse(list(self.base.glob(".install.staging-*")))
        backups = list(self.base.glob("install.previous-*"))
        self.assertEqual(len(backups), 1)
        self.assertEqual((backups[0] / "saves/card.bin").read_bytes(), b"save")
        cache = self.workspace / "scripts/__pycache__"
        cache.mkdir()
        (cache / "junk.pyc").write_bytes(b"old bytecode")
        for dependency in ("tools/ps2recomp", "deps/raylib"):
            cache = self.workspace / dependency / "__pycache__"
            cache.mkdir()
            (cache / "junk.pyc").write_bytes(b"old bytecode")
        result, events = self.run_setup()
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_tampered_cached_source_is_refused_before_stages(self):
        result, _ = self.run_setup()
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        cached = self.workspace / "scripts/translate_pal.py"
        cached.write_text("raise RuntimeError('must not run')\n", encoding="utf-8")
        runner = "Drakengard.exe" if self.windows else "Drakengard"
        original = (self.install / runner).read_bytes()
        result, events = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("workspace source changed/does not match cache key", result.stdout)
        self.assertEqual([e["stage"] for e in events if e["event"] == "stage" and e["status"] == "started"],
                         ["verify-inputs", "workspace"])
        self.assertEqual((self.install / runner).read_bytes(), original)
        self.assertFalse((self.base / "workspace.setup.lock").exists())
        self.assertFalse((self.base / "install.setup.lock").exists())

    def test_tampered_cached_dependency_sources_are_refused_before_stages(self):
        for dependency in ("tools/ps2recomp", "deps/raylib"):
            with self.subTest(dependency=dependency):
                self.workspace = self.base / ("workspace-" + dependency.replace("/", "-"))
                result, _ = self.run_setup()
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                cached = self.workspace / dependency / "CMakeLists.txt"
                cached.write_text("project(tampered)\n", encoding="utf-8")
                result, events = self.run_setup()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("workspace source changed/does not match cache key", result.stdout)
                self.assertEqual(
                    [e["stage"] for e in events if e["event"] == "stage" and e["status"] == "started"],
                    ["verify-inputs", "workspace"],
                )

    def test_ffmpeg_patch_is_included_in_fresh_workspace_digest(self):
        ps2recomp = self.base / "windows-ps2recomp"
        cmake = ps2recomp / "ps2xRuntime/CMakeLists.txt"
        cmake.parent.mkdir(parents=True)
        cmake.write_text(offline_deps._ORIGINAL, encoding="utf-8")
        ffmpeg = self.base / "patch-ffmpeg"
        ffmpeg.mkdir()
        profile = local_setup.load_profile(self.source / "config/profile.json")
        profile.update(install=str(self.base / "install"), manifest=make_build_kit.verify_kit(self.kit))
        state_path = local_setup._prepare_workspace(
            self.workspace, "windows-key", "windows-x64", profile,
            local_setup.sha256(self.source / "config/profile.json"), self.kit,
            self.source, ps2recomp, self.raylib, ffmpeg,
        )
        self.assertIn("# DRAKENGARD_OFFLINE_FFMPEG", (
            self.workspace / "tools/ps2recomp/ps2xRuntime/CMakeLists.txt"
        ).read_text(encoding="utf-8"))
        stored_digest = json.loads(state_path.read_text(encoding="utf-8"))["source_digest"]
        self.assertEqual(stored_digest, local_setup._source_digest(self.workspace))
        local_setup._prepare_workspace(
            self.workspace, "windows-key", "windows-x64", profile,
            local_setup.sha256(self.source / "config/profile.json"), self.kit,
            self.source, ps2recomp, self.raylib, ffmpeg,
        )
        self.assertEqual(stored_digest, local_setup._source_digest(self.workspace))

    def test_windows_package_command_stages_runtime_dll_directory(self):
        clang = self.base / "fake-clang" / "clang++"
        clang.parent.mkdir()
        clang.write_text("")
        env = {"PATH": str(clang.parent)}
        with mock.patch.object(local_setup.shutil, "which", return_value=str(clang)) as which:
            command = local_setup._package_command("windows-x64", self.base / "stage", self.iso, env)
        self.assertEqual(command[command.index("--clang-bin") + 1], str(clang.parent))
        which.assert_called_once_with("clang++", path=str(clang.parent))

    def test_relative_paths_from_other_working_directory(self):
        cwd = self.base / "caller"
        cwd.mkdir()
        install = self.base / "relative-install"
        workspace = self.base / "relative-workspace"
        command = [
            sys.executable, str(ROOT / "scripts/local_setup.py"),
            "--kit", "../kit", "--iso", "../iso", "--bios", "../bios", "--mec", "../mec",
            "--install-dir", "../relative-install", "--workspace", "../relative-workspace",
        ]
        result = subprocess.run(command, cwd=cwd, text=True, capture_output=True,
                                env=os.environ.copy())
        events = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(events[0]["install"], str(install))
        self.assertEqual(events[-1], {"event": "end", "status": "ok", "install": str(install)})
        self.assertTrue((workspace / "setup-state.json").is_file())

    def test_failed_build_and_package_validation_leave_old_install(self):
        self.install.mkdir()
        (self.install / "saves").mkdir()
        (self.install / "saves/card.bin").write_bytes(b"old")
        result, events = self.run_setup(env={"FAIL_BUILD": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual((self.install / "saves/card.bin").read_bytes(), b"old")
        self.assertFalse(list(self.base.glob(".install.staging-*")))
        self.assertFalse((self.base / "install.setup.lock").exists())
        result, events = self.run_setup(env={"BAD_PACKAGE": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual((self.install / "saves/card.bin").read_bytes(), b"old")
        self.assertFalse(list(self.base.glob(".install.staging-*")))

    def test_lock_and_workspace_mismatch_refuse_without_install(self):
        lock = self.base / "install.setup.lock"
        lock.write_text("someone else\n")
        result, events = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.install.exists())
        self.assertFalse(self.workspace.exists())
        self.assertEqual(lock.read_text(), "someone else\n")
        self.assertEqual([e["stage"] for e in events if e["event"] == "stage"],
                         ["verify-inputs", "verify-inputs"])
        lock.unlink()
        self.workspace.mkdir()
        (self.workspace / "setup-state.json").write_text('{"key":"wrong"}', encoding="utf-8")
        (self.workspace / "CMakeCache.txt").write_text("foreign", encoding="utf-8")
        result, _ = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.install.exists())

    def test_workspace_lock_contention_precedes_workspace_changes(self):
        lock = self.base / "workspace.setup.lock"
        lock.write_text("someone else\n")
        result, _ = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.workspace.exists())
        self.assertFalse(self.install.exists())
        self.assertEqual(lock.read_text(), "someone else\n")
        self.assertFalse((self.base / "install.setup.lock").exists())

    def test_load_profile_rejects_non_object_json(self):
        profile_path = self.base / "not-an-object.json"
        for value in ("[]", '"profile"'):
            profile_path.write_text(value, encoding="utf-8")
            with self.subTest(value=value), self.assertRaises(local_setup.SetupError):
                local_setup.load_profile(profile_path)


if __name__ == "__main__":
    unittest.main()
