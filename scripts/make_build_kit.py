"""Assemble and verify a portable Drakengard build kit."""
import argparse
import fnmatch
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import sys

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_public_tree import allowed_path
from lift import TOOL_COMMIT

ROOT = Path(__file__).resolve().parent.parent
PROFILE = "SLES-52322-1.01"
HEX = re.compile(r"[0-9a-f]{64}\Z")


def safe_relpath(base: Path, relative: str) -> Path:
    if "\\" in relative or ":" in relative:
        raise ValueError(f"Unsafe relative path: {relative!r}")
    rel = PurePosixPath(relative)
    if not relative or rel.is_absolute() or rel.as_posix() != relative or any(
            part in ("", ".", "..") for part in rel.parts):
        raise ValueError(f"Unsafe relative path: {relative!r}")
    path = Path(base).joinpath(*rel.parts)
    if not path.resolve(strict=False).is_relative_to(Path(base).resolve()):
        raise ValueError(f"Unsafe relative path: {relative!r}")
    return path


def _git(root: Path, *args: str) -> str:
    try:
        return subprocess.check_output(["git", "-C", str(root), *args], stderr=subprocess.PIPE).decode()
    except (OSError, subprocess.CalledProcessError) as error:
        raise ValueError(f"Git checkout required at {root}: {error}") from error


def _source_files(root: Path) -> list[str]:
    if not _git(root, "rev-parse", "--is-inside-work-tree").strip() == "true":
        raise ValueError(f"Source root must be a git worktree: {root}")
    public = ("scripts", "native", "config/profile.json", "config/Drakengard.ini",
              "config/Bindings.default_keyboard.ini", "config/Bindings.default_gamepad.ini",
              "README.md", "LICENSE")
    try:
        status = subprocess.check_output(
            ["git", "-C", str(root), "status", "--porcelain=v1", "-z", "--untracked-files=all",
             "--ignored=matching", "--", *public], stderr=subprocess.PIPE)
    except (OSError, subprocess.CalledProcessError) as error:
        raise ValueError(f"Git checkout required at {root}: {error}") from error
    dirty = []
    for record in status.split(b"\0"):
        if not record:
            continue
        # -z porcelain paths are unquoted; after the status prefix, preserve spaces verbatim.
        relative = os.fsdecode(record[3:])
        if "__pycache__" not in PurePosixPath(relative).parts and not relative.endswith((".pyc", ".pyo")):
            dirty.append(relative)
    if dirty:
        raise ValueError("Selected public source paths must be clean (including untracked and ignored files)")
    files = _git(root, "ls-files", "-z", "--", *public).split("\0")
    return [rel for rel in files if rel and (allowed_path(rel) or rel in {
        "config/profile.json", "config/Drakengard.ini",
        "config/Bindings.default_keyboard.ini", "config/Bindings.default_gamepad.ini"})]


def _check_ps2recomp(root: Path) -> None:
    if _git(root, "rev-parse", "--is-inside-work-tree").strip() != "true":
        raise ValueError(f"ps2recomp must be a git checkout: {root}")
    if _git(root, "rev-parse", "HEAD").strip() != TOOL_COMMIT:
        raise ValueError(f"ps2recomp must be at pinned commit {TOOL_COMMIT}")
    if _git(root, "status", "--porcelain"):
        raise ValueError("ps2recomp checkout must be clean")


def _copy_tracked_files(src: Path, dst: Path) -> None:
    try:
        tracked = subprocess.check_output(
            ["git", "-C", str(src), "ls-files", "-z"], stderr=subprocess.PIPE).split(b"\0")
    except (OSError, subprocess.CalledProcessError) as error:
        raise ValueError(f"Cannot list tracked ps2recomp files: {error}") from error
    for raw in tracked:
        if not raw:
            continue
        relative = os.fsdecode(raw)
        rel = safe_relpath(src, relative)
        info = rel.lstat()
        if not stat.S_ISREG(info.st_mode):
            raise ValueError(f"Unsupported tracked ps2recomp entry: {relative}")
        target = safe_relpath(dst, relative)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(rel, target)


def _validate_tree(path: Path, exclude=None) -> list[tuple[PurePosixPath, Path, os.stat_result]]:
    root = Path(path)
    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"Not a directory: {root}")
    root = root.resolve()
    entries = []
    for current, dirs, files in os.walk(root, topdown=True, followlinks=False):
        dirs.sort()
        files.sort()
        current_path = Path(current)
        for name in dirs + files:
            item = current_path / name
            rel = PurePosixPath(item.relative_to(root).as_posix())
            if exclude and exclude(rel):
                if name in dirs:
                    dirs.remove(name)
                continue
            info = item.lstat()
            if stat.S_ISLNK(info.st_mode):
                target = os.readlink(item)
                if Path(target).is_absolute() or not item.resolve(strict=False).is_relative_to(root):
                    raise ValueError(f"Unsafe symlink: {item}")
                entries.append((rel, item, info))
                if name in dirs:
                    dirs.remove(name)
            elif stat.S_ISREG(info.st_mode):
                if name in dirs:
                    dirs.remove(name)
                entries.append((rel, item, info))
            elif stat.S_ISDIR(info.st_mode):
                continue
            else:
                raise ValueError(f"Unsupported special file: {item}")
    return sorted(entries, key=lambda e: e[0].as_posix())


def _launcher_runtime_entry(relative: PurePosixPath) -> bool:
    if len(relative.parts) != 1:
        return False
    name = relative.name
    return (name in {"config", "data", "logs", "saves", "mc0", "mc1"}
            or name.endswith((".log", ".dxvk-cache")))


def tree_digest(path: Path, exclude=None) -> str:
    entries = _validate_tree(Path(path), exclude)
    digest = hashlib.sha256()
    for rel, item, info in entries:
        name = rel.as_posix().encode("utf-8")
        digest.update(len(name).to_bytes(4, "big"))
        digest.update(name)
        if stat.S_ISLNK(info.st_mode):
            target = os.readlink(item).encode("utf-8")
            digest.update(b"L" + len(target).to_bytes(4, "big") + target)
        else:
            digest.update(b"F")
            content_hash = bytes.fromhex(_sha(item))
            digest.update(content_hash)
    return digest.hexdigest()


def copy_tree(src: Path, dst: Path, exclude=None) -> None:
    source, destination = Path(src), Path(dst)
    entries = _validate_tree(source, exclude)  # Validate all copied entries before creating output.
    if destination.is_symlink():
        raise ValueError(f"Destination is a symlink: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.mkdir(exist_ok=True)
    if not destination.is_dir():
        raise ValueError(f"Destination is not a directory: {destination}")
    for rel, item, info in entries:
        if exclude and any(exclude(PurePosixPath("/".join(rel.parts[:i])))
                           for i in range(1, len(rel.parts) + 1)):
            continue
        out = destination.joinpath(*rel.parts)
        out.parent.mkdir(parents=True, exist_ok=True)
        if stat.S_ISLNK(info.st_mode):
            os.symlink(os.readlink(item), out)
        else:
            shutil.copy2(item, out)


def _sha(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def verify_kit(kit_dir: Path) -> dict:
    root = Path(kit_dir)
    if root.is_symlink() or not root.is_dir():
        raise ValueError("Kit must be a real directory")
    manifest_path = root / "manifest.json"
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ValueError(f"Cannot read manifest: {error}") from error
    if (manifest.get("schema") != 1 or manifest.get("kit") != "drakengard-build-kit"
            or manifest.get("target") not in {"windows-x64", "linux-x64"}
            or manifest.get("profile") != PROFILE or manifest.get("ps2recomp_commit") != TOOL_COMMIT):
        raise ValueError("Unsupported or mismatched kit manifest")
    if not isinstance(manifest.get("profile_sha256"), str) or not HEX.fullmatch(manifest["profile_sha256"]):
        raise ValueError("Invalid profile hash")
    trees, files = manifest.get("trees"), manifest.get("files")
    if not isinstance(trees, list) or not isinstance(files, list):
        raise ValueError("Invalid manifest entries")
    used = set()
    tree_names = set()
    tree_paths = {}
    for entry in trees:
        if not isinstance(entry, dict) or not all(isinstance(entry.get(k), str) for k in ("name", "path", "sha256")):
            raise ValueError("Invalid tree entry")
        name = entry["name"]
        if (name not in {"source", "ps2recomp", "raylib", "launcher", "ffmpeg"}
                and not re.fullmatch(r"toolchain-[A-Za-z0-9._-]+", name)):
            raise ValueError(f"Unknown tree name: {name}")
        path = safe_relpath(root, entry["path"])
        if (name in tree_names or entry["path"] in used or path.is_symlink() or not path.is_dir()
                or not path.resolve().is_relative_to(root.resolve()) or not HEX.fullmatch(entry["sha256"])):
            raise ValueError(f"Invalid tree: {entry['path']}")
        tree_names.add(name)
        tree_paths[name] = path
        used.add(entry["path"])
        exclude = _launcher_runtime_entry if name == "launcher" else None
        if tree_digest(path, exclude) != entry["sha256"]:
            raise ValueError(f"Tree hash mismatch: {entry['path']}")
    if (not {"source", "ps2recomp", "raylib", "launcher"} <= tree_names
            or tree_names - {"source", "ps2recomp", "raylib", "launcher", "ffmpeg"}
            - {name for name in tree_names if re.fullmatch(r"toolchain-[A-Za-z0-9._-]+", name)}):
        raise ValueError("Missing required tree")
    file_paths = set()
    file_names = set()
    for entry in files:
        if not isinstance(entry, dict) or not all(isinstance(entry.get(k), str) for k in ("name", "path", "sha256")):
            raise ValueError("Invalid file entry")
        if entry["name"] != "recompiler" or entry["name"] in file_names:
            raise ValueError(f"Invalid or duplicate file name: {entry['name']}")
        path = safe_relpath(root, entry["path"])
        if (entry["path"] in file_paths or path.is_symlink() or not path.is_file()
                or not path.resolve().is_relative_to(root.resolve()) or not HEX.fullmatch(entry["sha256"])):
            raise ValueError(f"Invalid file: {entry['path']}")
        file_paths.add(entry["path"])
        file_names.add(entry["name"])
        if _sha(path) != entry["sha256"]:
            raise ValueError(f"File hash mismatch: {entry['path']}")
    if "recompiler" not in file_names:
        raise ValueError("Missing recompiler file")
    path_entries = manifest.get("path_entries")
    if not isinstance(path_entries, list) or any(not isinstance(p, str) for p in path_entries):
        raise ValueError("Invalid path_entries")
    if len(set(path_entries)) != len(path_entries):
        raise ValueError("Duplicate path entry")
    for relative in path_entries:
        path = safe_relpath(root, relative)
        if (path.is_symlink() or not path.is_dir()
                or not any(name.startswith("toolchain-")
                           and path.resolve().is_relative_to(tree.resolve())
                           for name, tree in tree_paths.items())):
            raise ValueError(f"Invalid PATH directory: {relative}")
    profile = root / "source/config/profile.json"
    if profile.is_symlink() or not profile.is_file() or _sha(profile) != manifest["profile_sha256"]:
        raise ValueError("Profile hash mismatch")
    template = root / "source/config/Drakengard.ini"
    if template.is_symlink() or not template.is_file():
        raise ValueError("Missing or unsafe source/config/Drakengard.ini")
    for name in ("local_setup.py", "local_fingerprints.py", "prepare_pal.py",
                 "translate_pal.py", "build_pal.py", "package_pal.py"):
        script = root / "source/scripts" / name
        if script.is_symlink() or not script.is_file():
            raise ValueError(f"Missing required source script: {name}")
    return manifest


def _filtered_copy(src: Path, dst: Path, excluded) -> None:
    copy_tree(src, dst, lambda p: p.as_posix() in excluded or p.name in excluded
              or any(fnmatch.fnmatchcase(p.name, pattern) for pattern in excluded))


def _licenses(root: Path, component: str) -> list[str]:
    if not root.exists():
        return []
    return [f"{component}/{p.relative_to(root).as_posix()}" for p in root.rglob("*")
            if p.is_file() and not p.is_symlink() and p.name.lower().startswith("license")]


def create_kit(out: Path, target: str, recompiler: Path, raylib: Path, launcher: Path,
               ps2recomp: Path | None = None, ffmpeg: Path | None = None,
               toolchains=(), path_entries=(), version="1", source_root: Path = ROOT) -> dict:
    out = Path(out)
    if target not in {"windows-x64", "linux-x64"}:
        raise ValueError("Unsupported target")
    if out.is_symlink() or (out.exists() and (not out.is_dir() or any(out.iterdir()))):
        raise ValueError("--out must not exist or be an empty directory")
    out.mkdir(parents=True, exist_ok=True)
    source_root = Path(source_root)
    source_files = _source_files(source_root)
    profile = source_root / "config/profile.json"
    template = source_root / "config/Drakengard.ini"
    if not profile.is_file() or profile.is_symlink() or not template.is_file() or template.is_symlink():
        raise ValueError("Source root must contain config/profile.json and config/Drakengard.ini")
    required_scripts = ("local_setup.py", "local_fingerprints.py", "prepare_pal.py",
                        "translate_pal.py", "build_pal.py", "package_pal.py")
    scripts_dir = source_root / "scripts"
    if scripts_dir.is_symlink() or not scripts_dir.is_dir() or any(
           (scripts_dir / name).is_symlink()
           or not (scripts_dir / name).is_file() for name in required_scripts):
        raise ValueError("Source root is missing required build scripts")
    src_dst = out / "source"
    src_dst.mkdir()
    for relative in source_files:
        source = source_root / relative
        if source.is_symlink() or not source.is_file():
            continue
        dest = src_dst / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, dest)
    ps2recomp = Path(ps2recomp or source_root / "tools/ps2recomp")
    raylib, launcher = Path(raylib), Path(launcher)
    _check_ps2recomp(ps2recomp)
    _copy_tracked_files(ps2recomp, out / "ps2recomp")
    if not (raylib / "CMakeLists.txt").is_file() or not (raylib / "src").is_dir():
        raise ValueError("raylib must contain CMakeLists.txt and src/")
    _filtered_copy(raylib, out / "deps/raylib", {".git", "examples", "projects", "__pycache__"})
    if target == "windows-x64" and ffmpeg is None:
        raise ValueError("Windows kits require --ffmpeg")
    if ffmpeg is not None:
        ffmpeg = Path(ffmpeg)
        if not (ffmpeg / "include").is_dir() or not (ffmpeg / "bin").is_dir():
            raise ValueError("FFmpeg must contain include/ and bin/")
        if target == "windows-x64" and not any((ffmpeg / "bin").glob("avcodec.lib")):
            raise ValueError("Windows FFmpeg must contain bin/avcodec.lib")
        copy_tree(ffmpeg, out / "deps/ffmpeg", lambda p: p.parts[0] in {".git", "__pycache__"})
    recomp = Path(recompiler)
    if recomp.is_symlink() or not recomp.is_file() or recomp.stat().st_size == 0:
        raise ValueError("Recompiler must be a nonempty regular file")
    if target == "windows-x64" and recomp.suffix.lower() != ".exe":
        raise ValueError("Windows recompiler must be an .exe")
    if target == "linux-x64" and recomp.suffix.lower() == ".exe":
        raise ValueError("Linux recompiler must not be an .exe")
    (out / "bin").mkdir()
    recomp_dst = out / "bin" / recomp.name
    shutil.copy2(recomp, recomp_dst)
    launcher = Path(launcher)
    launcher_entries = _validate_tree(launcher)
    forbidden_dirs = {"saves", "config", "data", "mc0", "mc1"}
    forbidden_files = {"drakengard.exe", "drakengard", "drakengard.ini", "ui_smoke_test.txt",
                       "controls.ini", "launcher.ini"}
    for rel, _, _ in launcher_entries:
        if (any(part.casefold() in forbidden_dirs for part in rel.parts)
                or rel.name.casefold() in forbidden_files
                or rel.name.casefold().endswith((".log", ".ps2", ".mcd", ".iso", ".bin"))):
            raise ValueError(f"Launcher directory contains game/private data: {rel}")
    for current, dirs, _ in os.walk(launcher):
        if any(name.casefold() in forbidden_dirs for name in dirs):
            raise ValueError("Launcher directory contains game/private data")
    _filtered_copy(launcher, out / "launcher", set())
    required_launcher = "DrakengardLauncher.exe" if target == "windows-x64" else "DrakengardLauncher"
    if not (out / "launcher" / required_launcher).is_file():
        raise ValueError(f"Missing launcher executable: {required_launcher}")
    trees = [
        ("source", "source"), ("ps2recomp", "ps2recomp"),
        ("raylib", "deps/raylib"), ("launcher", "launcher")
    ]
    if ffmpeg is not None:
        trees.append(("ffmpeg", "deps/ffmpeg"))
    entries = []
    for index, toolchain in enumerate(toolchains):
        toolchain = Path(toolchain)
        name = toolchain.name
        if not re.fullmatch(r"[A-Za-z0-9._-]+", name) or name in {".", ".."}:
            raise ValueError(f"Unsafe toolchain name: {name}")
        rel = f"toolchain/{name}"
        if any(e[1] == rel for e in trees):
            raise ValueError(f"Duplicate toolchain: {name}")
        copy_tree(toolchain, out / rel, lambda p: p.parts[0] in {".git", "__pycache__"})
        trees.append((f"toolchain-{name}", rel))
        bin_path = out / rel / "bin"
        if bin_path.is_dir():
            entries.append(f"{rel}/bin")
        elif (any((out / rel / exe).is_file() for exe in
                  ("python.exe", "python", "cmake.exe", "cmake", "ninja.exe", "ninja"))
              or any(p.is_file() and os.access(p, os.X_OK) for p in (out / rel).iterdir())):
            entries.append(rel)
    for relative in path_entries:
        path = safe_relpath(out, relative)
        if (not path.is_dir() or path.is_symlink()
                or not any(relative == rel or relative.startswith(rel + "/")
                           for name, rel in trees if name.startswith("toolchain-"))):
            raise ValueError(f"PATH entry is not an existing kit directory: {relative}")
        if relative not in entries:
            entries.append(relative)
    manifest = {
        "schema": 1, "kit": "drakengard-build-kit", "version": version,
        "target": target, "profile": PROFILE, "profile_sha256": _sha(src_dst / "config/profile.json"),
        "ps2recomp_commit": TOOL_COMMIT,
        "trees": [{"name": name, "path": rel, "sha256": tree_digest(out / rel)} for name, rel in trees],
        "files": [{"name": "recompiler", "path": f"bin/{recomp.name}", "sha256": _sha(recomp_dst)}],
        "path_entries": entries,
    }
    notices = ["Third-party components included in this build kit:", "", "Drakengard source: LICENSE"]
    for name, rel in trees:
        if name == "source":
            continue
        notices.append(f"{name}:")
        licenses = _licenses(out / rel, rel)
        notices.extend(f"  {item}" for item in licenses)
    (out / "THIRD_PARTY_NOTICES.txt").write_text("\n".join(notices) + "\n", encoding="utf-8")
    tmp = out / ".manifest.json.tmp"
    tmp.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, out / "manifest.json")
    return manifest


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--target", choices=("windows-x64", "linux-x64"))
    parser.add_argument("--recompiler", type=Path)
    parser.add_argument("--raylib", type=Path)
    parser.add_argument("--launcher", type=Path)
    parser.add_argument("--ps2recomp", type=Path)
    parser.add_argument("--ffmpeg", type=Path)
    parser.add_argument("--toolchain", type=Path, action="append")
    parser.add_argument("--path-entry", action="append")
    parser.add_argument("--version")
    parser.add_argument("--source-root", type=Path)
    parser.add_argument("--verify", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.verify:
            if any(value is not None for value in (args.out, args.target, args.recompiler, args.raylib,
                                                    args.launcher, args.ps2recomp, args.ffmpeg,
                                                    args.toolchain, args.path_entry, args.version,
                                                    args.source_root)):
                parser.error("--verify cannot be combined with assemble options")
            verify_kit(args.verify)
        else:
            required = ("out", "target", "recompiler", "raylib", "launcher")
            missing = [f"--{name.replace('_', '-')}" for name in required if getattr(args, name) is None]
            if missing:
                parser.error("assemble requires " + ", ".join(missing))
            create_kit(args.out, args.target, args.recompiler, args.raylib, args.launcher,
                       args.ps2recomp, args.ffmpeg, args.toolchain or [], args.path_entry or [],
                       args.version or "1", args.source_root or ROOT)
        return 0
    except (OSError, ValueError) as error:
        print(f"Build kit refused/failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
