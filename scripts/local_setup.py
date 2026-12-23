"""Prepare and install a private, reproducible Drakengard local build."""
import sys

sys.dont_write_bytecode = True

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import tempfile
import time

import make_build_kit
from config_ini import Ini, migrate_legacy
from check_public_tree import allowed_path
from offline_deps import patch_offline_ffmpeg

PROFILE = "SLES-52322-1.01"
PROFILE_KEYS = {"iso", "elf", "bios", "boot_plan", "hardware_state", "mec"}
HEX = re.compile(r"[0-9a-f]{64}\Z")
VERSION = "local-setup-1"


class SetupError(Exception):
    pass


class RuntimeSetupError(SetupError):
    pass


def emit(event, **values):
    print(json.dumps({"event": event, **values}, ensure_ascii=False), flush=True)


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def load_profile(path):
    try:
        profile = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise SetupError(f"Cannot read profile: {error}") from error
    if not isinstance(profile, dict):
        raise SetupError(f"Invalid {PROFILE} profile")
    hashes, sizes = profile.get("sha256"), profile.get("input_sizes")
    if (profile.get("schema") != 1 or profile.get("profile") != PROFILE
            or not isinstance(hashes, dict) or not isinstance(sizes, dict)
            or any(not isinstance(hashes.get(key), str) or not HEX.fullmatch(hashes[key])
                   for key in PROFILE_KEYS)
            or type(sizes.get("iso")) is not int or sizes["iso"] <= 0):
        raise SetupError(f"Invalid {PROFILE} profile")
    return profile


def verify_inputs(profile, iso, bios):
    paths = {"iso": Path(iso), "bios": Path(bios)}
    for name, path in paths.items():
        if path.is_symlink() or not path.is_file() or path.stat().st_size <= 0:
            raise SetupError(f"{name} input must be a nonempty regular file: {path}")
    hashes = {name: sha256(path) for name, path in paths.items()}
    for name in ("iso",):
        if paths[name].stat().st_size != profile["input_sizes"][name]:
            raise SetupError(f"{name} input has the wrong size")
    for name in paths:
        if hashes[name] != profile["sha256"][name]:
            raise SetupError(f"{name} input hash does not match profile")
    return hashes


def _source_digest(root):
    root = Path(root)
    return hashlib.sha256(json.dumps({
        "scripts": _source_tree_digest(root / "scripts") if (root / "scripts").is_dir() else None,
        "native": _source_tree_digest(root / "native") if (root / "native").is_dir() else None,
        "profile": sha256(root / "config/profile.json"),
        "config_template": sha256(root / "config/Drakengard.ini"),
        "ps2recomp": _source_tree_digest(root / "tools/ps2recomp"),
        "raylib": _source_tree_digest(root / "deps/raylib"),
        "ffmpeg": (_source_tree_digest(root / "deps/ffmpeg")
                   if (root / "deps/ffmpeg").exists() or (root / "deps/ffmpeg").is_symlink()
                   else None),
    }, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _source_tree_digest(root):
    root = Path(root)
    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"Not a directory: {root}")
    root = root.resolve()
    entries = []
    for current, dirs, files in os.walk(root, topdown=True, followlinks=False):
        kept_dirs = []
        for name in sorted(dirs):
            if name == "__pycache__":
                continue
            item = Path(current) / name
            if not stat.S_ISDIR(item.lstat().st_mode):
                raise ValueError(f"Unsupported file: {item}")
            kept_dirs.append(name)
        dirs[:] = kept_dirs
        for name in sorted(files):
            if name.endswith((".pyc", ".pyo")):
                continue
            item = Path(current) / name
            info = item.lstat()
            if not stat.S_ISREG(info.st_mode):
                raise ValueError(f"Unsupported file: {item}")
            entries.append((item.relative_to(root).as_posix(), item, info))
    digest = hashlib.sha256()
    for relative, item, info in sorted(entries):
        name = relative.encode("utf-8")
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        digest.update(b"F" + bytes([bool(info.st_mode & 0o111)]))
        digest.update(bytes.fromhex(sha256(item)))
    return digest.hexdigest()


def _host_target():
    return "windows-x64" if os.name == "nt" else "linux-x64"


def _tree_exclude(*names):
    return lambda relative: (relative.name in names or relative.as_posix() in names
                             or any(relative.match(pattern) for pattern in names if "*" in pattern))


def _launcher_runtime_entry(relative):
    return (len(relative.parts) == 1
            and (relative.name in {"config", "data", "logs", "saves", "mc0", "mc1"}
                 or relative.name.endswith((".log", ".dxvk-cache"))))


def _copy_public(source, destination):
    source, destination = Path(source), Path(destination)
    for base in ("scripts", "native", "config/profile.json", "config/Drakengard.ini", "README.md", "LICENSE"):
        item = source / base
        if not item.exists():
            continue
        entries = [item] if item.is_file() else item.rglob("*")
        for entry in entries:
            if entry.is_symlink() or not entry.is_file():
                continue
            relative = entry.relative_to(source).as_posix()
            if relative not in {"config/profile.json", "config/Drakengard.ini"} and not allowed_path(relative):
                continue
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(entry, target)


def _cache_key(target, profile_hash, input_hashes, kit, source_root, ps2recomp,
               raylib, ffmpeg, recompiler):
    if kit:
        source = {"kit_manifest": sha256(Path(kit) / "manifest.json")}
    else:
        source = {
            "scripts": make_build_kit.tree_digest(Path(source_root) / "scripts"),
            "native": make_build_kit.tree_digest(Path(source_root) / "native"),
            "ps2recomp": make_build_kit.tree_digest(ps2recomp),
            "raylib": make_build_kit.tree_digest(raylib),
            "ffmpeg": make_build_kit.tree_digest(ffmpeg) if ffmpeg else None,
            "recompiler": sha256(recompiler),
        }
    data = {"version": VERSION, "target": target, "profile_sha256": profile_hash,
            "inputs": input_hashes, **source}
    return hashlib.sha256(json.dumps(data, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _prepare_workspace(workspace, key, target, profile, profile_hash, kit, source_root,
                       ps2recomp, raylib, ffmpeg):
    workspace = Path(workspace)
    if workspace.is_symlink():
        raise SetupError(f"workspace must not be a symlink: {workspace}")
    workspace.mkdir(parents=True, exist_ok=True)
    state_path = workspace / "setup-state.json"
    if any(workspace.iterdir()):
        if state_path.is_symlink():
            raise SetupError(f"workspace state must not be a symlink: {state_path}")
        try:
            state = json.loads(state_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeError, json.JSONDecodeError) as error:
            raise SetupError(f"workspace {workspace} does not match this setup/cache key; choose fresh --workspace") from error
        if not isinstance(state, dict) or state.get("key") != key:
            raise SetupError(f"workspace {workspace} does not match this setup/cache key; choose fresh --workspace")
        if state.get("profile") != PROFILE or state.get("source_digest") != _source_digest(workspace):
            raise SetupError("workspace source changed/does not match cache key; use fresh workspace")
        state["install"] = str(profile["install"])
        tmp = state_path.with_suffix(".tmp")
        tmp.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
        os.replace(tmp, state_path)
    else:
        if kit:
            tree = next(e for e in profile["manifest"]["trees"] if e["name"] == "source")
            make_build_kit.copy_tree(Path(kit) / tree["path"], workspace)
        else:
            _copy_public(source_root, workspace)
        make_build_kit.copy_tree(ps2recomp, workspace / "tools/ps2recomp",
                                 _tree_exclude(".git", "__pycache__"))
        make_build_kit.copy_tree(raylib, workspace / "deps/raylib",
                                 _tree_exclude(".git", "examples", "projects", "__pycache__"))
        if ffmpeg:
            make_build_kit.copy_tree(ffmpeg, workspace / "deps/ffmpeg",
                                     _tree_exclude(".git", "__pycache__"))
            runtime_cmake = workspace / "tools/ps2recomp/ps2xRuntime/CMakeLists.txt"
            if target == "windows-x64" and runtime_cmake.is_file():
                patch_offline_ffmpeg(workspace / "tools/ps2recomp")
        state = {"key": key, "complete": False, "target": target,
                 "profile": PROFILE, "install": str(profile["install"]),
                 "source_digest": _source_digest(workspace)}
        (workspace / "setup-state.json").write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
    profile_path = workspace / "config/profile.json"
    if not profile_path.is_file() or profile_path.is_symlink() or sha256(profile_path) != profile_hash:
        raise SetupError("workspace profile is missing or does not match the setup profile")
    return state_path


def run_stage(name, cmd, env, cwd, logdir, events=True):
    if events:
        emit("stage", stage=name, status="started")
    logdir.mkdir(parents=True, exist_ok=True)
    log = logdir / f"{name}.log"
    with log.open("w", encoding="utf-8", errors="replace") as stream:
        result = subprocess.run(cmd, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT, check=False)
    emit("log", path=str(log))
    if result.returncode:
        tail = log.read_text(encoding="utf-8", errors="replace").splitlines()[-30:]
        raise RuntimeSetupError(f"{name} failed ({result.returncode}):\n" + "\n".join(tail))
    if events:
        emit("stage", stage=name, status="completed")


def _launcher_forbidden(path):
    return any((Path(path) / item).exists()
               for item in ("Drakengard.exe", "Drakengard", "Drakengard.ini"))


def _hash_file(path, expected, label):
    if path.is_symlink() or not path.is_file() or sha256(path) != expected:
        raise SetupError(f"Invalid packaged {label}")


def _validate(staging, target, profile):
    root = Path(staging)
    if root.is_symlink():
        raise SetupError("staging directory is a symlink")
    runner = "Drakengard.exe" if target == "windows-x64" else "Drakengard"
    launcher = "DrakengardLauncher.exe" if target == "windows-x64" else "DrakengardLauncher"
    required = [root / runner, root / "config/Drakengard.ini", root / "data/boot-plan.bin",
                root / "data/hardware-state.bin", root / "data/Europe.bin",
                root / "data/Europe.mec", root / launcher]
    for path in required:
        if path.is_symlink() or not path.is_file():
            raise SetupError(f"Missing or unsafe package file: {path.relative_to(root)}")
    if target == "linux-x64" and not os.access(root / runner, os.X_OK):
        raise SetupError("Linux runner is not executable")
    for path in (root / "data", root / "config"):
        if path.is_symlink():
            raise SetupError(f"Unsafe package directory: {path.relative_to(root)}")
    if not (root / "config").is_dir():
        raise SetupError("Missing or unsafe package directory: config")
    if (root / "data/boot.elf").exists() or (root / "data/boot.elf").is_symlink():
        raise SetupError("Package must not contain data/boot.elf")
    hashes = profile["sha256"]
    for rel, key in (("data/boot-plan.bin", "boot_plan"), ("data/hardware-state.bin", "hardware_state"),
                     ("data/Europe.bin", "bios"), ("data/Europe.mec", "mec")):
        _hash_file(root / rel, hashes[key], rel)
    try:
        ini = Ini.read(root / "config/Drakengard.ini")
    except (OSError, UnicodeError) as error:
        raise SetupError(f"Cannot read config/Drakengard.ini: {error}") from error
    expected_paths = {"boot_elf": "data/boot.elf", "boot_plan": "data/boot-plan.bin",
                      "hardware_state": "data/hardware-state.bin", "bios": "data/Europe.bin",
                      "mec": "data/Europe.mec"}
    if ini.get("Config", "version") != "1" or not ini.get("Firmware", "iso"):
        raise SetupError("config/Drakengard.ini has invalid Config/Firmware settings")
    for key, path in expected_paths.items():
        if ini.get("Firmware", key) != path:
            raise SetupError(f"config/Drakengard.ini has invalid Firmware/{key}")
        if key != "boot_elf" and ini.get("Firmware", key + "_sha256") != hashes[key]:
            raise SetupError(f"config/Drakengard.ini has invalid Firmware/{key}_sha256")


def _merge_user_path(source, destination, root, overwrite=False):
    if destination.is_symlink():
        raise SetupError(f"Refusing to merge through symlink: {destination}")
    if source.is_symlink():
        if source.resolve(strict=False).is_relative_to(root.resolve()) and not destination.exists():
            destination.parent.mkdir(parents=True, exist_ok=True)
            os.symlink(os.readlink(source), destination)
        return
    if source.is_dir():
        destination.mkdir(parents=True, exist_ok=True)
        for child in source.iterdir():
            _merge_user_path(child, destination / child.name, root, overwrite)
    elif source.is_file() and (overwrite or not destination.exists()):
        destination.parent.mkdir(parents=True, exist_ok=True)
        fd, temp_name = tempfile.mkstemp(prefix=f".{destination.name}.setup-", dir=destination.parent)
        os.close(fd)
        temp = Path(temp_name)
        try:
            shutil.copy2(source, temp)
            os.replace(temp, destination)
        finally:
            if temp.exists():
                temp.unlink()


def _activate(staging, install, state_path):
    install = Path(install)
    if install.is_symlink() or (install.exists() and not install.is_dir()):
        raise SetupError(f"install path must be a real directory: {install}")
    if install.exists():
        for name in ("saves", "mc0", "mc1"):
            source = install / name
            if source.is_dir() and not source.is_symlink():
                _merge_user_path(source, Path(staging) / name, source)
        old_config = install / "config"
        new_ini_path = Path(staging) / "config/Drakengard.ini"
        new_ini = Ini.read(new_ini_path)
        old_ini_path = old_config / "Drakengard.ini"
        if old_config.is_dir() and not old_config.is_symlink():
            for item in old_config.iterdir():
                if item.name in {"Drakengard.ini", "controls.ini", "launcher.ini"}:
                    continue
                _merge_user_path(item, Path(staging) / "config" / item.name, install)
        if old_ini_path.is_file() and not old_ini_path.is_symlink():
            new_ini.merge_sections(Ini.read(old_ini_path), exclude={"Config", "Firmware"})
        else:
            migrate_legacy(new_ini, install)
        new_ini.validate()
        from package_pal import atomic_write
        atomic_write(new_ini_path, new_ini.text().encode("utf-8"))
        backup = install.parent / f"{install.name}.previous-{time.time_ns()}"
        os.replace(install, backup)
        try:
            os.replace(staging, install)
        except BaseException:
            os.replace(backup, install)
            raise
    else:
        os.replace(staging, install)
    state = json.loads(Path(state_path).read_text(encoding="utf-8"))
    state["complete"] = True
    state["install"] = str(install)
    temp = Path(state_path).with_suffix(".tmp")
    temp.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
    os.replace(temp, state_path)


def _package_command(target, staging, iso, env):
    command = [sys.executable, "scripts/package_pal.py", "--out", str(staging)]
    if target == "windows-x64":
        clang = shutil.which("clang++", path=env.get("PATH"))
        if clang is None:
            clang = shutil.which("clang++.exe", path=env.get("PATH"))
        if clang is None:
            raise SetupError("clang++ is required on PATH to stage Windows runtime DLLs")
        command += ["--clang-bin", str(Path(clang).parent)]
    return [*command, str(iso)]


def _parser():
    class Parser(argparse.ArgumentParser):
        def error(self, message):
            raise SetupError(message)
    parser = Parser(description=__doc__)
    for name in ("iso", "bios", "install-dir"):
        parser.add_argument("--" + name, type=Path, required=True)
    for name in ("kit", "source-root", "workspace", "launcher-dir", "recompiler",
                 "raylib-dir", "ffmpeg-dir"):
        parser.add_argument("--" + name, type=Path)
    parser.add_argument("--jobs", type=int)
    return parser


def main(argv=None):
    current_stage = "setup"
    locks = []
    try:
        args = _parser().parse_args(argv)
        for name in ("iso", "bios", "install_dir", "workspace", "kit",
                     "source_root", "launcher_dir", "recompiler", "raylib_dir", "ffmpeg_dir"):
            path = getattr(args, name)
            if path is not None:
                setattr(args, name, Path(os.path.abspath(path)))
        if args.jobs is not None and args.jobs <= 0:
            raise SetupError("--jobs must be positive")
        kit = None
        manifest = None
        root = Path(__file__).resolve().parents[1]
        if args.kit:
            forbidden = (args.source_root, args.launcher_dir, args.recompiler, args.raylib_dir, args.ffmpeg_dir)
            if any(forbidden):
                raise SetupError("kit mode forbids source/launcher/recompiler/raylib/ffmpeg overrides")
            kit = args.kit
            manifest = make_build_kit.verify_kit(kit)
            target = manifest["target"]
            if target != _host_target():
                raise SetupError(f"Kit target {target} is incompatible with host {_host_target()}")
            entries = {item["name"]: item for item in manifest["trees"]}
            for name in ("source", "ps2recomp", "raylib", "launcher"):
                if name not in entries:
                    raise SetupError(f"Kit manifest is missing required tree: {name}")
            source_root = kit / entries["source"]["path"]
            ps2recomp = kit / entries["ps2recomp"]["path"]
            raylib = kit / entries["raylib"]["path"]
            ffmpeg_entry = next((e for e in manifest["trees"] if e["name"] == "ffmpeg"), None)
            ffmpeg = kit / ffmpeg_entry["path"] if ffmpeg_entry else None
            launcher_dir = kit / entries["launcher"]["path"]
            recomp_entry = next((e for e in manifest["files"] if e["name"] == "recompiler"), None)
            if recomp_entry is None:
                raise SetupError("Kit manifest is missing required file: recompiler")
            recompiler = make_build_kit.safe_relpath(kit, recomp_entry["path"])
        else:
            source_root = args.source_root or root
            launcher_dir = args.launcher_dir
            if not launcher_dir:
                raise SetupError("--launcher-dir is required in dev mode")
            target = "windows-x64" if __import__("build_paths").target_is_windows() else "linux-x64"
            recompiler = args.recompiler or __import__("build_paths").recompiler_executable(source_root)
            if recompiler.is_symlink() or not recompiler.is_file():
                raise SetupError(f"Recompiler must be a regular file: {recompiler}")
            raylib = args.raylib_dir or next((p for p in (
                source_root / "build/linux/native/_deps/raylib-src",
                source_root / "build/native/_deps/raylib-src") if p.is_dir()), None)
            if not raylib:
                raise SetupError("raylib source not found; pass --raylib-dir")
            ffmpeg = args.ffmpeg_dir or (source_root / "build/native/ThirdParty/ffmpeg-prefix/src/ffmpeg_external")
            if not ffmpeg.is_dir():
                ffmpeg = None
            ps2recomp = source_root / "tools/ps2recomp"
            profile_path = source_root / "config/profile.json"
            for filename in ("build_pal.py", "prepare_pal.py", "translate_pal.py", "package_pal.py"):
                if not (source_root / "scripts" / filename).is_file():
                    raise SetupError(f"Missing source script: scripts/{filename}")
        profile_path = source_root / "config/profile.json"
        profile = load_profile(profile_path)
        if kit and profile["profile"] != manifest["profile"]:
            raise SetupError("Kit profile mismatch")
        profile_hash = sha256(profile_path)
        emit("start", target=target, install=str(args.install_dir))
        current_stage = "verify-inputs"
        emit("stage", stage="verify-inputs", status="started")
        input_hashes = verify_inputs(profile, args.iso, args.bios)
        emit("stage", stage="verify-inputs", status="completed")
        install = args.install_dir
        if install.is_symlink() or (install.exists() and not install.is_dir()):
            raise SetupError(f"install path must be a real directory: {install}")
        workspace = args.workspace or install.parent / (install.name + ".setup")
        resolved_install = install.resolve(strict=False)
        resolved_workspace = workspace.resolve(strict=False)
        if (resolved_workspace == resolved_install
                or resolved_workspace.is_relative_to(resolved_install)
                or resolved_install.is_relative_to(resolved_workspace)):
            raise SetupError("workspace and install paths must not overlap")
        lock_paths = sorted((
            workspace.parent / f"{workspace.name}.setup.lock",
            install.parent / f"{install.name}.setup.lock",
        ), key=lambda path: str(path))
        for path in lock_paths:
            path.parent.mkdir(parents=True, exist_ok=True)
            try:
                lock_fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
            except FileExistsError as error:
                raise SetupError(f"Setup lock already exists: {path}") from error
            locks.append(path)
            os.write(lock_fd, str(os.getpid()).encode())
            os.close(lock_fd)
        install.parent.mkdir(parents=True, exist_ok=True)
        current_stage = "workspace"
        emit("stage", stage="workspace", status="started")
        key = _cache_key(target, profile_hash, input_hashes, kit, source_root, ps2recomp,
                         raylib, ffmpeg, recompiler)
        state_path = _prepare_workspace(workspace, key, target,
                                        {**profile, "install": str(install), "manifest": manifest},
                                        profile_hash, kit, source_root, ps2recomp, raylib, ffmpeg)
        emit("stage", stage="workspace", status="completed")
        env = os.environ.copy()
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        from lift import TOOL_COMMIT
        env["DRAKENGARD_PS2RECOMP_COMMIT"] = TOOL_COMMIT
        if kit:
            env.pop("CMAKE_TOOLCHAIN_FILE", None)
            if manifest["path_entries"]:
                env["PATH"] = os.pathsep.join([*(str(kit / p) for p in manifest["path_entries"]),
                                               *([env["PATH"]] if env.get("PATH") else [])])
        logdir = Path(workspace) / "logs"
        stages = (
            ("prepare", [[sys.executable, "scripts/local_fingerprints.py", "header"],
                          [sys.executable, "scripts/prepare_pal.py", str(args.iso), str(args.bios)]]),
            ("translate", [[sys.executable, "scripts/translate_pal.py"]]),
        )
        for name, commands in stages:
            current_stage = name
            emit("stage", stage=name, status="started")
            if name == "translate":
                expected_recompiler = __import__("build_paths").recompiler_executable(
                    workspace, windows=(target == "windows-x64"))
                expected_recompiler.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(recompiler, expected_recompiler)
            for command in commands:
                run_stage(name, command, env, workspace, logdir, events=False)
            emit("stage", stage=name, status="completed")
        current_stage = "build"
        emit("stage", stage="build", status="started")
        command = [sys.executable, "scripts/build_pal.py", "--packaged", "--offline",
                   "--skip-prepare", "--skip-translate", "--skip-package",
                   "--deps", str(Path(workspace) / "deps"), "--recompiler", str(recompiler)]
        if args.jobs:
            command += ["--jobs", str(args.jobs)]
        command += [str(args.iso), str(args.bios)]
        run_stage("build", command, env, workspace, logdir, events=False)
        staging = install.parent / f".{install.name}.staging-{os.getpid()}-{time.time_ns()}"
        install.parent.mkdir(parents=True, exist_ok=True)
        try:
            current_stage = "package"
            emit("stage", stage="package", status="started")
            run_stage("package", _package_command(target, staging, args.iso, env),
                      env, workspace, logdir, events=False)
            emit("stage", stage="package", status="completed")
            current_stage = "launcher"
            emit("stage", stage="launcher", status="started")
            if _launcher_forbidden(launcher_dir):
                raise SetupError("Launcher directory contains game/private data")
            exclude = _tree_exclude("ui_smoke_test.txt", "config/launcher.ini", "*.log")
            make_build_kit.copy_tree(
                launcher_dir, staging, lambda relative:
                _launcher_runtime_entry(relative) or exclude(relative))
            emit("stage", stage="launcher", status="completed")
            current_stage = "validate"
            emit("stage", stage="validate", status="started")
            _validate(staging, target, profile)
            emit("stage", stage="validate", status="completed")
            current_stage = "activate"
            emit("stage", stage="activate", status="started")
            _activate(staging, install, state_path)
            emit("stage", stage="activate", status="completed")
        except BaseException:
            if staging.exists() and not staging.is_symlink():
                shutil.rmtree(staging)
            raise
        emit("end", status="ok", install=str(install))
        return 0
    except Exception as error:
        emit("error", stage=current_stage, message=str(error))
        emit("end", status="failed", install=str(locals().get("args", argparse.Namespace(install_dir="")).install_dir))
        return 1 if isinstance(error, RuntimeSetupError) else (
            2 if isinstance(error, (SetupError, ValueError, OSError)) else 1)
    finally:
        for lock in locks:
            try:
                lock.unlink()
            except FileNotFoundError:
                pass


if __name__ == "__main__":
    sys.exit(main())
