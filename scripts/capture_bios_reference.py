"""Capture an isolated, private BIOS reference trace."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
from pathlib import PureWindowsPath
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
BUTTONS = dict(zip(("select", "l3", "r3", "start", "up", "right", "down", "left",
                    "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square"), range(16)))
RESERVED = {"DRAKENGARD_BIOS_TRACE", "DRAKENGARD_BIOS_TRACE_STOP_FILE", "DRAKENGARD_MEMORY_CARD",
            "DRAKENGARD_READ_ONLY_MEMORY_CARD", "DRAKENGARD_PAD_CONTROL", "DRAKENGARD_DIAGNOSTIC_HIDDEN",
            "DRAKENGARD_VIRTUAL_PAD", "DRAKENGARD_IOP_VIDEO_EVENTS", "DRAKENGARD_IOP_RUNTIME_BUDGET",
            "DRAKENGARD_BIOS_TRACE_STOP_AFTER_BOOTENDS"}


def sha256_file(path, chunk_size=4 * 1024 * 1024):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(chunk_size), b""):
            digest.update(chunk)
    return digest.hexdigest()


def copy_verified(src: Path, dst: Path):
    if not src.is_file():
        raise ValueError(f"source is not a regular file: {src}")
    before = sha256_file(src)
    size = 0
    dst.parent.mkdir(parents=True, exist_ok=True)
    with src.open("rb") as source, dst.open("xb") as target:
        for chunk in iter(lambda: source.read(4 * 1024 * 1024), b""):
            target.write(chunk)
            size += len(chunk)
    if before != sha256_file(src) or before != sha256_file(dst):
        raise ValueError(f"source changed during copy: {src}")
    return before, size


def build_runner_command(exe, elf_copy, iso_abs, bundle_copy, bundle_sha, hw_copy, hw_sha,
                         bios_copy, bios_sha, mec_copy, mec_sha, firmware_init_only=False):
    cmd = [str(exe), str(elf_copy), str(iso_abs), str(bundle_copy), bundle_sha, str(hw_copy), hw_sha,
           str(bios_copy), bios_sha, str(mec_copy), mec_sha,
           "--ee-firmware-init" if firmware_init_only else "--ee-firmware-entry"]
    assert len(cmd) == 12
    return cmd


def _is_git_ignored(repo_root, path):
    return subprocess.run(["git", "check-ignore", "-q", "--", str(path)], cwd=repo_root,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def validate_out_dir(out_dir: Path, repo_root: Path = ROOT):
    if out_dir.exists() or out_dir.is_symlink():
        raise ValueError("out-dir must not already exist")
    p = out_dir.resolve()
    if p.exists() or p.is_symlink():
        raise ValueError("out-dir must not already exist")
    root = repo_root.resolve()
    try:
        p.relative_to(root)
    except ValueError:
        pass
    else:
        if not _is_git_ignored(root, p):
            raise ValueError("refusing non-ignored output directory inside repository")
    return p


def validate_private_wine_prefix(prefix: Path, *, must_not_exist=True):
    expanded = prefix.expanduser()
    if not expanded.is_absolute():
        raise ValueError("wine-prefix must be a private, non-default absolute path")
    p = expanded.resolve()
    if p == (Path.home() / ".wine").resolve() or p == Path("/root/.wine"):
        raise ValueError("wine-prefix must be a private, non-default absolute path")
    if must_not_exist and p.exists():
        raise ValueError("wine-prefix must be a fresh capture-owned path that does not already exist")
    return p


def validate_trace_name(name: str) -> str:
    if (not isinstance(name, str) or not name or Path(name).name != name or
            PureWindowsPath(name).name != name or any(c in name for c in "/\\:") or
            name[0] in ".- " or name[-1] in " ." or
            not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]*\.bin", name)):
        raise ValueError("trace-name must be a safe .bin basename")
    reserved = {"CON", "PRN", "AUX", "NUL"}
    stem = name[:-4]
    if stem.upper() in reserved or stem.split(".")[0].upper() in reserved or re.fullmatch(
            r"(?:COM|LPT)[1-9]", stem.split(".")[0].upper()):
        raise ValueError("trace-name uses a reserved Windows device name")
    return name


def send_pad_command(pad_path, seq, buttons, hold_ms):
    if hold_ms == 0 and buttons != 0xffff:
        raise ValueError("zero hold requires neutral buttons")
    temp = pad_path.with_name(pad_path.name + f".{seq}.tmp")
    temp.write_text(f"D1PAD1 {seq} {buttons:04X} {hold_ms}\n", encoding="ascii")
    os.replace(temp, pad_path)


def _initial_pad_text():
    return "D1PAD1 1 FFFF 0\n"


def parse_extra_env(items):
    result = {}
    for item in items:
        if "=" not in item:
            raise ValueError(f"invalid extra env: {item}")
        raw_key, value = item.split("=", 1)
        key = raw_key.upper()
        suffix = key.removeprefix("DRAKENGARD_")
        if (not key.startswith("DRAKENGARD_") or not suffix or
                not all(char.isascii() and (char.isalnum() or char == "_") for char in suffix) or
                not value or "\0" in value):
            raise ValueError(f"invalid extra env: {key}")
        if key in RESERVED:
            raise ValueError(f"cannot override reserved environment key {key}")
        result[key] = value
    return result


def _summarize_trace(path):
    from reference_trace import summarize
    return summarize(path)


def _compare_summaries(reference, candidate):
    from reference_trace import compare_summaries
    return compare_summaries(reference, candidate)


def _load_summary(path):
    if path.suffix == ".json":
        value = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(value, dict):
            raise ValueError(f"summary must be a JSON object: {path}")
        return value
    return _summarize_trace(path)


def _exclusive_json(path, value):
    with path.open("x", encoding="utf-8") as stream:
        json.dump(value, stream, sort_keys=True, indent=2)
        stream.write("\n")


def _write_json(path, value):
    path.write_text(json.dumps(value, sort_keys=True, indent=2) + "\n", encoding="utf-8")


def _read_status(path):
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        return value if isinstance(value, dict) else None
    except (OSError, json.JSONDecodeError):
        return None


def _parse_pad(spec):
    try:
        sec, names, hold = spec.split(":")
        at, hold = float(sec), int(hold)
        if not 0 <= at <= 3600 or not 0 <= hold <= 10000:
            raise ValueError
        buttons = 0xffff
        if names != "none":
            for name in names.split(","):
                buttons &= ~(1 << BUTTONS[name])
        if hold == 0 and (names != "none"):
            raise ValueError
        return at, buttons, hold
    except (ValueError, KeyError) as error:
        raise ValueError(f"invalid --pad-at {spec!r}; expected SECONDS:BUTTONS:HOLD_MS") from error


def _terminate(proc, deps):
    if proc.poll() is not None:
        return
    if os.name == "nt":
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
    else:
        if proc.pid > 1:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except (ProcessLookupError, PermissionError):
                pass
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        if os.name != "nt" and proc.pid > 1:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                pass
        else:
            proc.kill()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()


def _wine_cleanup(d, env, prefix, cwd):
    server = d.which("wineserver")
    if not server:
        return
    if (not prefix or env.get("WINEPREFIX") != str(prefix) or
            prefix == (Path.home() / ".wine").resolve() or
            not (prefix / ".bios-capture-owned").is_file()):
        return
    for flag in ("-k", "-w"):
        try:
            d.run_subprocess([server, flag], env=env, cwd=str(cwd), timeout=15,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except (OSError, subprocess.SubprocessError):
            pass


def _run_one_attempt(options, d, out, attempt, base_env, command, use_wine, wine, prefix,
                     pads, iso, before, copied):
    adir = out / f"attempt-{attempt}"
    adir.mkdir(mode=0o700)
    trace, stop_file = adir / options.trace_name, adir / "trace.stop"
    pad_path, events_path = adir / "pad-control.txt", adir / "pad-events.jsonl"
    pad_path.write_text(_initial_pad_text(), encoding="ascii")
    events_path.touch()
    env = dict(base_env)
    env.update({"DRAKENGARD_BIOS_TRACE": str(trace),
                "DRAKENGARD_BIOS_TRACE_STOP_FILE": str(stop_file),
                "DRAKENGARD_PAD_CONTROL": str(pad_path)})
    if options.stop_after_bootends:
        env["DRAKENGARD_BIOS_TRACE_STOP_AFTER_BOOTENDS"] = str(options.stop_after_bootends)
    if options.card:
        card_copy = adir / "card" / "Slot1.ps2"
        copy_verified(options.card, card_copy)
        env.pop("DRAKENGARD_MEMORY_CARD", None)
        env.pop("DRAKENGARD_READ_ONLY_MEMORY_CARD", None)
        env["DRAKENGARD_READ_ONLY_MEMORY_CARD" if options.read_only_card else "DRAKENGARD_MEMORY_CARD"] = str(card_copy)
    argv = ([wine] + command) if use_wine else command
    proc = None
    timed_out = close_timed_out = False
    early_exit = False
    stop_reason = None
    stop_touched_at = None
    trace_closed = False
    trace_error = None
    attempt_error = None
    summary = None
    pad_index = 0
    status_path = Path(str(trace) + ".status.json")
    start = d.monotonic()
    try:
        with (adir / "stdout.log").open("wb") as stdout, (adir / "stderr.log").open("wb") as stderr:
            proc = d.popen_factory(argv, cwd=str(adir), env=env, stdout=stdout, stderr=stderr,
                                   **({"start_new_session": True} if os.name != "nt" else
                                      {"creationflags": getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)}))
        while True:
            status = _read_status(status_path)
            if status and status.get("closed") is True:
                trace_closed = True
                if stop_touched_at is None:
                    stop_touched_at = d.monotonic()
                if stop_reason is None:
                    stop_reason = ("bootends" if options.stop_after_bootends and
                                   status.get("bootends", 0) == options.stop_after_bootends else "trace_closed")
                break
            elapsed = d.monotonic() - start
            if stop_reason is None:
                if options.stop_after_bootends and status and status.get("bootends", 0) >= options.stop_after_bootends:
                    stop_reason = "bootends"
                elif options.stop_after_frames and status and status.get("last_checkpoint_frame", 0) >= options.stop_after_frames:
                    stop_reason = "frames"
                elif elapsed >= options.seconds:
                    stop_reason, timed_out = "timeout", True
                if stop_reason:
                    stop_file.write_text("", encoding="ascii")
                    stop_touched_at = d.monotonic()
            elif stop_touched_at is not None and d.monotonic() - stop_touched_at >= options.close_timeout:
                close_timed_out = True
                break
            if proc.poll() is not None:
                status = _read_status(status_path)
                if status and status.get("closed") is True:
                    trace_closed = True
                    if stop_touched_at is None:
                        stop_touched_at = d.monotonic()
                    if stop_reason is None:
                        stop_reason = ("bootends" if options.stop_after_bootends and
                                       status.get("bootends", 0) == options.stop_after_bootends else "trace_closed")
                    break
                stop_reason = stop_reason or "process_exited"
                if not (options.firmware_init_only and proc.returncode in (0, 5)):
                    early_exit = True
                break
            if stop_reason is None:
                while pad_index < len(pads) and pads[pad_index][0] <= elapsed:
                    _, buttons, hold = pads[pad_index]
                    seq = pad_index + 2
                    send_pad_command(pad_path, seq, buttons, hold)
                    with events_path.open("a", encoding="utf-8") as log:
                        log.write(json.dumps({"sequence": seq, "buttons": f"{buttons:04X}", "hold_ms": hold,
                                              "at_monotonic_offset": elapsed}) + "\n")
                    pad_index += 1
            d.sleep(0.2)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        attempt_error = str(error)
        stop_reason = stop_reason or "error"
    finally:
        if proc is not None:
            _terminate(proc, d)
        if use_wine:
            _wine_cleanup(d, env, prefix, adir)
    after_stat = iso.stat()
    iso_unchanged = before["size"] == after_stat.st_size and before["mtime_ns"] == after_stat.st_mtime_ns
    after = {"size": after_stat.st_size, "mtime_ns": after_stat.st_mtime_ns, "sha256": None}
    if trace.exists():
        try:
            summary = _summarize_trace(trace)
            _write_json(adir / "summary.json", summary)
        except Exception as error:
            trace_error = str(error)
    final_status = _read_status(status_path)
    clean = bool(summary and summary.get("session_start") and summary.get("session_end")
                 and summary.get("dump_complete") and not summary.get("incomplete"))
    if final_status and (final_status.get("closed") is not True or final_status.get("incomplete")):
        clean = False
    bootends = summary.get("bootend_count", 0) if summary else 0
    failure_checkpoint = bool(summary and summary.get("failure_checkpoint", False))
    cutoff_exact = False
    if options.firmware_init_only:
        cutoff_ok = bool(summary and summary.get("firmware_init_return_count", 0) >= 1 and
                         proc and proc.returncode in (0, 5) and not early_exit)
    elif options.stop_after_bootends is not None:
        cutoff_exact = bool(summary and bootends == options.stop_after_bootends and
                            summary.get("close_reason", 0) == 1)
        cutoff_ok = cutoff_exact and not early_exit
    elif options.stop_after_frames is not None:
        cutoff_ok = bool(summary and summary.get("last_checkpoint_frame", 0) >= options.stop_after_frames
                         and stop_touched_at is not None and not early_exit and
                         summary.get("close_reason", 0) == 2)
    else:
        cutoff_ok = (stop_touched_at is not None and stop_reason != "process_exited" and not early_exit and
                     summary and summary.get("close_reason", 0) == 2)
    result = {"schema": 1, "attempt": attempt, "utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
              "command_roles": {"argv": argv, "audio_disabled": True},
              "environment": {k: v for k, v in env.items() if k.startswith(("DRAKENGARD_", "WINE"))},
              "process_exit_code": proc.returncode if proc else None, "timed_out": timed_out,
              "stop_reason": stop_reason, "close_timed_out": close_timed_out,
              "trace_closed_cleanly": clean, "bootend_count": bootends,
              "failure_checkpoint": failure_checkpoint,
              "min_bootends": options.min_bootends,
              "cutoff_exact": cutoff_exact,
              "capture_ok": bool(clean and final_status and final_status.get("closed") is True and
                                 iso_unchanged and bootends >= options.min_bootends and cutoff_ok and
                                 not close_timed_out and not failure_checkpoint and
                                 (options.firmware_init_only or not early_exit)),
              "iso_unchanged": iso_unchanged, "pad_events_count": pad_index, "audio_disabled": True,
              "hardware_gpu_verified": False}
    if trace_error:
        result["trace_error"] = trace_error
        result["capture_ok"] = False
    if attempt_error:
        result["error"] = attempt_error
        result["capture_ok"] = False
    _write_json(adir / "manifest.json", result)
    return result, summary, env, adir


def run_capture(options, deps=None):
    d = SimpleNamespace(popen_factory=subprocess.Popen, run_subprocess=subprocess.run,
                        which=shutil.which, sleep=time.sleep, monotonic=time.monotonic)
    if deps:
        for key, value in (deps.items() if isinstance(deps, dict) else vars(deps).items()):
            setattr(d, key, value)
    out = validate_out_dir(options.out_dir)
    sources = {"exe": options.exe, "elf": options.elf, "bundle": options.bundle,
               "hardware": options.hardware, "bios": options.bios, "mec": options.mec}
    for role, path in sources.items():
        if not path.is_file():
            raise ValueError(f"{role} is not a regular file: {path}")
    sizes = {"bios": 4 * 1024 * 1024, "mec": 4, "hardware": 28}
    for role, size in sizes.items():
        if sources[role].stat().st_size != size:
            raise ValueError(f"{role} must be exactly {size} bytes")
    if not 16 <= sources["bundle"].stat().st_size <= 512 * 1024 or sources["bundle"].read_bytes()[:8] != b"D1IOP01\0":
        raise ValueError("invalid bundle size or magic")
    if sources["elf"].stat().st_size == 0 or sources["elf"].read_bytes()[:4] != b"\x7fELF":
        raise ValueError("boot ELF is empty or invalid")
    for path in (sources["bios"],):
        companions = (Path(str(path) + ".rom1"), path.with_suffix(".rom1"))
        if any(x.exists() or x.is_symlink() for x in companions):
            raise ValueError(f"ROM1 companion must be absent beside BIOS: {path}")
    if options.read_only_card and not options.card:
        raise ValueError("--read-only-card requires --card")
    if options.card and (not options.card.is_file() or options.card.stat().st_size != 8650752):
        raise ValueError("card must be a regular 8650752-byte image")
    if not 1 <= options.seconds <= 3600 or not 1 <= options.close_timeout <= 120:
        raise ValueError("seconds/close-timeout outside allowed bounds")
    if options.wineboot_timeout < 5 or options.wineboot_timeout > 300:
        raise ValueError("wineboot-timeout outside allowed bounds")
    if options.min_bootends not in range(3) or options.stop_after_bootends not in (None, 1, 2):
        raise ValueError("invalid bootend count")
    if not 1 <= options.retries <= 5:
        raise ValueError("retries must be between 1 and 5")
    if options.stop_after_frames is not None and options.stop_after_frames < 1:
        raise ValueError("stop-after-frames must be >= 1")
    if options.stop_after_bootends is not None and options.stop_after_frames is not None:
        raise ValueError("choose only one of --stop-after-bootends or --stop-after-frames")
    if options.firmware_init_only and (options.stop_after_bootends is not None or
                                       options.stop_after_frames is not None):
        raise ValueError("--firmware-init-only cannot be combined with bootend/frame cutoffs")
    options.trace_name = validate_trace_name(options.trace_name)
    extras = parse_extra_env(options.extra_env)
    pads = sorted((_parse_pad(x) for x in options.pad_at), key=lambda x: x[0])

    iso = options.iso.resolve(strict=True)
    before = {"size": iso.stat().st_size, "mtime_ns": iso.stat().st_mtime_ns, "sha256": sha256_file(iso)}
    exe = sources["exe"].resolve()
    use_wine = options.wine or (not options.no_wine and os.name != "nt" and exe.suffix.lower() == ".exe")
    wine = d.which("wine") if use_wine else None
    if use_wine and not wine:
        raise ValueError("wine requested but not found")
    prefix = validate_private_wine_prefix(options.wine_prefix or out / "wine-prefix") if use_wine else None
    out.mkdir(parents=True, exist_ok=False, mode=0o700)
    inputs_dir = out / "inputs"
    inputs_dir.mkdir()
    copied = {}
    for role in ("elf", "bundle", "hardware", "bios", "mec"):
        src = sources[role]
        digest, size = copy_verified(src, inputs_dir / src.name)
        copied[role] = {"source_label": src.name, "sha256": digest, "size": size, "copy_sha256": digest}
    for candidate in (inputs_dir / (sources["bios"].name + ".rom1"),
                      (inputs_dir / sources["bios"].name).with_suffix(".rom1")):
        if candidate.exists() or candidate.is_symlink():
            raise ValueError("ROM1 companion unexpectedly exists in copied inputs")
    controlled_env = {"WINEPREFIX", "WINEDEBUG", "WINEDLLOVERRIDES"}
    env = {k: v for k, v in os.environ.copy().items()
           if not k.upper().startswith("DRAKENGARD_") and k.upper() not in controlled_env}
    env.update({"DRAKENGARD_VIRTUAL_PAD": "1", "DRAKENGARD_IOP_VIDEO_EVENTS": "1",
                "DRAKENGARD_IOP_RUNTIME_BUDGET": "1000000", "DRAKENGARD_DIAGNOSTIC_HIDDEN": "1",
                "DRAKENGARD_INTERNAL_SCALE": "1", "DRAKENGARD_CPU_GS_WORKER": "1",
                "DRAKENGARD_GS_DIRECT_TINY": "1", "WINEDEBUG": "-all",
                "MANGOHUD": "0", "WINEDLLOVERRIDES": "mscoree=d;mshtml=d"})
    env.update(extras)
    if options.x_display:
        env["DISPLAY"] = options.x_display
        env.pop("WAYLAND_DISPLAY", None)
        env["XAUTHORITY"] = options.x_authority or ""
    elif options.no_display:
        env.pop("DISPLAY", None)
        env.pop("WAYLAND_DISPLAY", None)
    command = build_runner_command(exe, inputs_dir / sources["elf"].name, iso,
                                   inputs_dir / sources["bundle"].name, copied["bundle"]["sha256"],
                                   inputs_dir / sources["hardware"].name, copied["hardware"]["sha256"],
                                   inputs_dir / sources["bios"].name, copied["bios"]["sha256"],
                                   inputs_dir / sources["mec"].name, copied["mec"]["sha256"],
                                   options.firmware_init_only)
    if use_wine:
        env["WINEPREFIX"] = str(prefix)
        prefix.mkdir(parents=True, exist_ok=False, mode=0o700)
        (prefix / ".bios-capture-owned").write_text("owned by capture_bios_reference\n", encoding="ascii")
    git_commit = ""
    try:
        git_commit = d.run_subprocess(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True,
                                      text=True, timeout=10).stdout.strip()
    except (OSError, subprocess.SubprocessError, AttributeError):
        pass
    base_manifest = {"schema": 1, "utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
                     "git_commit": git_commit, "exe": {"path": str(exe), "sha256": sha256_file(exe),
                     "size": exe.stat().st_size}, "inputs": copied, "iso": {"before": before},
                     "environment": {k: v for k, v in env.items() if k.startswith(("DRAKENGARD_", "WINE"))},
                     "audio_disabled": True, "hardware_gpu_verified": False,
                     "graphics_note": "Reference capture may use host software OpenGL (e.g. llvmpipe) on a headless X server; no hardware-GPU acceleration, FPS, or visual-equivalence claim is made."}
    wine_error = None
    try:
        if use_wine:
            with (out / "wineboot.log").open("wb") as log:
                result = d.run_subprocess([wine, "wineboot", "-u"], cwd=str(out), env=env,
                                          stdout=log, stderr=subprocess.STDOUT, timeout=options.wineboot_timeout)
            if result.returncode:
                raise RuntimeError(f"wineboot exited {result.returncode}")
        attempts, selected, selected_summary, selected_env = [], None, None, env
        for attempt in range(1, options.retries + 1):
            result, summary, attempt_env, _ = _run_one_attempt(
                options, d, out, attempt, env, command, use_wine, wine, prefix, pads, iso, before, copied)
            attempts.append({"attempt": attempt, "capture_ok": result["capture_ok"],
                             "stop_reason": result["stop_reason"], "bootend_count": result["bootend_count"],
                             "trace_closed_cleanly": result["trace_closed_cleanly"],
                             "failure_checkpoint": result.get("failure_checkpoint", False),
                             "process_exit_code": result["process_exit_code"]})
            if result["capture_ok"] and not result.get("failure_checkpoint", False):
                selected, selected_summary, selected_env = result, summary, attempt_env
                break
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        wine_error = str(error)
        attempts = []
        selected = selected_summary = None
    finally:
        if use_wine:
            _wine_cleanup(d, env, prefix, out)
    after_stat = iso.stat()
    after = {"size": after_stat.st_size, "mtime_ns": after_stat.st_mtime_ns, "sha256": None}
    iso_unchanged = before["size"] == after["size"] and before["mtime_ns"] == after["mtime_ns"]
    if options.verify_iso_hash_after:
        after["sha256"] = sha256_file(iso)
        iso_unchanged = iso_unchanged and before["sha256"] == after["sha256"]
    if selected_summary:
        _write_json(out / "summary.json", selected_summary)
    selected_ok = bool(selected and iso_unchanged)
    observed = selected or (attempts[-1] if attempts else {})
    manifest = {**base_manifest, "iso": {"before": before, "after": after},
                "capture_ok": selected_ok, "successful_attempt": selected.get("attempt") if selected else None,
                "attempt_count": len(attempts), "attempt_results": attempts,
                 "attempt_dirs": [f"attempt-{x['attempt']}" for x in attempts],
                "bootend_count": observed.get("bootend_count", 0),
                "cutoff_exact": observed.get("cutoff_exact", False),
                "stop_reason": observed.get("stop_reason"),
                "trace_closed_cleanly": observed.get("trace_closed_cleanly", False),
                "timed_out": observed.get("timed_out", False),
                "iso_unchanged": iso_unchanged,
                "environment": {k: v for k, v in (selected_env if selected else env).items()
                                if k.startswith(("DRAKENGARD_", "WINE"))}}
    if wine_error:
        manifest.update({"capture_ok": False, "stage": "wineboot" if use_wine else "capture",
                         "error": wine_error})
    elif not selected and attempts:
        manifest["error"] = "all capture attempts failed"
    _write_json(out / "manifest.json", manifest)
    return manifest


def _parser():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="action", required=True)
    run = subs.add_parser("run")
    for name in ("exe", "elf", "iso", "bundle", "hardware", "bios", "mec", "out-dir"):
        run.add_argument("--" + name, type=Path, required=True)
    run.add_argument("--seconds", type=float, default=120)
    run.add_argument("--retries", type=int, default=1)
    run.add_argument("--close-timeout", type=float, default=20)
    run.add_argument("--stop-after-bootends", type=int)
    run.add_argument("--min-bootends", type=int, default=1)
    run.add_argument("--stop-after-frames", type=int)
    run.add_argument("--trace-name", default="trace.bin")
    run.add_argument("--firmware-init-only", action="store_true")
    wine_group = run.add_mutually_exclusive_group()
    wine_group.add_argument("--wine", action="store_true")
    wine_group.add_argument("--no-wine", action="store_true")
    run.add_argument("--wine-prefix", type=Path)
    run.add_argument("--wineboot-timeout", type=float, default=120)
    run.add_argument("--x-display")
    run.add_argument("--x-authority")
    run.add_argument("--no-display", action="store_true")
    run.add_argument("--card", type=Path)
    run.add_argument("--read-only-card", action="store_true")
    run.add_argument("--pad-at", action="append", default=[])
    run.add_argument("--extra-env", action="append", default=[])
    run.add_argument("--verify-iso-hash-after", action="store_true")
    sm = subs.add_parser("summarize")
    sm.add_argument("--trace", type=Path, required=True)
    sm.add_argument("--json", type=Path, required=True)
    co = subs.add_parser("compare")
    co.add_argument("--reference", type=Path, required=True)
    co.add_argument("--candidate", type=Path, required=True)
    co.add_argument("--json", type=Path)
    return parser


def main(argv=None, deps=None):
    parser = _parser()
    args = parser.parse_args(argv)
    try:
        if args.action == "run":
            result = run_capture(args, deps=deps)
            keys = ("capture_ok", "stop_reason", "bootend_count", "trace_closed_cleanly",
                    "iso_unchanged", "successful_attempt")
            print(json.dumps({key: result.get(key) for key in keys}, sort_keys=True))
            print(f"out_dir: {args.out_dir.resolve()}")
            return 0 if result["capture_ok"] else 2
        if args.action == "summarize":
            result = _summarize_trace(args.trace)
            _exclusive_json(args.json, result)
            print(json.dumps(result, sort_keys=True))
            return 0
        report = _compare_summaries(_load_summary(args.reference), _load_summary(args.candidate))
        if args.json:
            _exclusive_json(args.json, report)
        print(json.dumps({"equal": report.get("equal")}, sort_keys=True))
        for difference in report.get("differences", [])[:30]:
            print(difference)
        return 0 if report.get("equal") else 1
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"capture error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
