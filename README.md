# Drakengard PAL RU — experimental native Windows and Linux build

This source fork of [k1gs/Drakengard1Recompile](https://github.com/k1gs/Drakengard1Recompile) targets Russian PAL SLES-52322 version 1.01. Support for other revisions is unconfirmed. This is an unofficial research project. No game image, firmware, generated guest code or saves are distributed.

## Current status

| Stage | Status | Remaining verification |
| --- | --- | --- |
| Preparation | Local read-only input verification and experimental translation pipeline | Function discovery and translation coverage |
| Runtime | Windows build and EE/IOP startup have been exercised; Linux build and smoke tests are supported | Linux runtime and visual verification, runtime coverage and timing across later transitions |
| Presentation | Title screen and Chapter 3 save loading observed in earlier tests | Mission transition, visual accuracy and sustained execution |
| Graphics | Experimental OpenGL compute backend processes GS commands; raylib handles presentation | GS memory synchronization, textures, depth, blending, video and HUD |
| Audio and input | Host audio and controller paths are implemented | Continuous audio and broader in-game input verification |
| Saves | A copied card has loaded successfully | New save and subsequent reload on an isolated copy |
| Launcher | Stages 1–3: standalone Qt 6 launcher, shared controls, sound, Big Picture and save management | Real Windows build/launch, Qt Quick rendering, physical gamepad and real save/gameplay behavior |
| Checks | 156 Python tests; launcher CTest has 9 tests, including `config_test` | Full runtime and visual validation remain ongoing |

The GPU path is experimental. GPU execution alone does not establish a performance improvement or visual equivalence. The title's latch counter counts buffer updates, including repeats, and does not measure game FPS. Stable 60 FPS and sustained gameplay are unverified.

## Standalone launcher (Stages 1–3)

`native/launcher` contains a Qt 6 (C++20/QML) launcher with first-run setup, verification, controls, sound, saves and Big Picture support. Canary builds show a Debug tab by default; other builds can opt in with `DRAKENGARD_DEBUG_TAB=1`. Runtime logs are stored under `logs/launcher.log` and `logs/game.log`; the viewer refreshes live and logs are capped/rotated. In a release kit, after onboarding saves a verified config, the launcher automatically builds the runner with bundled Python and `source/scripts/local_setup.py` into `out/Drakengard`, shows progress and `logs/build.log` in Debug, then opens the installed launcher. `setup.cmd` remains available for manual setup.

With Qt 6.5 or later installed (CI is configured for Qt 6.8.3), build and test on Linux or Windows:

```sh
cmake -S native/launcher -B build/launcher -DCMAKE_BUILD_TYPE=Release
cmake --build build/launcher --config Release
ctest --test-dir build/launcher -C Release --output-on-failure
```

The executable is normally `build/launcher/bin/DrakengardLauncher`; multi-config generators add a configuration directory, for example `build/launcher/bin/Release/DrakengardLauncher.exe`. On Windows it uses the GUI subsystem.

The shared `config/Drakengard.ini` stores firmware paths and hashes in `[Firmware]`, versioned controller profiles in `[Input]`/`[Input.profile.*]`, volume and mute state in `[Audio]`, live scale in `[Graphics]`, window size in `[Launcher]`, and the selected card in `[Saves]`. Launcher, runner, packaging and setup integration is implemented, including fallback and migration. Legacy settings files are retained untouched and ignored. Setup and packaging preserve non-Firmware preferences on update and validate the final config. C++ and Python readers align on strict INI syntax and duplicate rejection.

Controls use the dependency-free shared `native/controls/` mapper in both launcher and runner. `config/Drakengard.ini` stores versioned named profiles, a selected device, key/gamepad bindings, axis directions, deadzones, sensitivity and inversion. Invalid values fall back safely; conflicts prevent saving. The launcher can create/reset profiles, select devices and capture inputs, with atomic saves and protection against unreadable or externally changed files. The runner merges keyboard and gamepad input, handles device disconnect/reconnect, and retains arrow polling. Keyboard and gamepad capture behavior is tested; real gameplay input is not verified.

`[Audio] volume` is the game-volume setting (0–100, default 5); mute stores the previous nonzero value in `last_volume`. It never changes system volume. Sound controls are unavailable while the game is active. Big Picture toggles fullscreen with Start/F11 and restores the previous `[Launcher]` window dimensions when leaving it.

Save management handles raw 8,650,752-byte PS2 cards, accepts formatted cards or erased all-`0xFF` blanks, and can create a blank card for the game to format. It supports card selection, import/export, manual backups, restore and delete. Backups are hash-deduplicated, manual backups are retained, and automatic backups are capped at ten. Operations use locks, atomic writes and safety backups; cards in use are protected. A valid selected card is automatically backed up before launch, and backup failure aborts launch. The selected card is passed to the runner through `DRAKENGARD_MEMORY_CARD`. Folder import supports raw `.ps2`/`.mcd` images, not PCSX2 folder-memory-card layouts.

Launcher CTest and the Python suite use synthetic fixtures/stubs; real save formatting and reload, gameplay input/runtime, Windows-native runtime, physical gamepads and Qt Quick GPU rendering remain unverified. The full Linux runner build (`cmake --build build/linux/native --target ps2EntryRunner`) succeeded; a real-game runtime check was skipped.

The public supported profile is `config/profile.json` (schema 1, `SLES-52322-1.01`), containing input sizes and SHA-256 values for the ISO, BIOS, MEC, derived boot plan and hardware state. Launcher CMake fails configure on a missing, malformed or incomplete profile; `scripts/local_fingerprints.py`, `scripts/prepare_pal.py` and the runner CMake overlay use it as their authority and verify MEC/hardware-state. `prepare_pal.py` reads BIOS ROMVER, maps the supported `0200E` prefix to `03 06 02 00`, checks the generated MEC hash, and writes the internal `work/pcsx2-reference/bios/Europe.mec` for packaging. These hashes are consistency data, not proof of authenticity: trust the distribution source and independently verify your own inputs and disc revision. The runtime package needs `boot-plan.bin` and `hardware-state.bin`. Before launch verification, the launcher regenerates missing or invalid MEC, `boot-plan.bin` and `hardware-state.bin` from verified ISO/BIOS, checks profile hashes, and writes only to canonical `data/` paths. After verifying the ISO, launcher extraction of `boot.elf` (offset `287*2048`, length `4873284`) is limited to the trusted lexical `<gameDir>/data/boot.elf`. Symlinked `data`/destination and aliases with the ISO, BIOS, MEC, boot-plan or hardware-state are rejected. Custom INI line-1 paths are verification-only and never overwritten. `scripts/package_pal.py` omits the private source ELF and refuses symlinked `data`/`data/boot.elf` before removing a stale regular copy.

At startup, the runner also extracts verified `boot.elf` from the verified ISO before ELF verification if trusted `<exe>/data/boot.elf` is missing or invalid. It verifies the ISO SHA-256 first, restricts the destination to `data/boot.elf`, rejects symlink/input aliases (ISO, boot-plan, hardware-state, BIOS or MEC), verifies a temporary extraction against the compiled ELF SHA-256, then directly atomically renames it. Failure leaves the destination unchanged. Fresh private packages without `data/boot.elf` can therefore launch when the ISO path is valid; launcher extraction remains primary and updates config. The user selects only the ISO and BIOS; MEC is generated from BIOS ROMVER during preparation, then packaged internally with the profile hash check.

Before starting a process, the launcher repeats verification asynchronously and aborts if the INI changes during verification. Windows starts `Drakengard.exe` directly; Linux starts the native `Drakengard` runner by default. Set `DRAKENGARD_LAUNCHER_WINE=1` to use `Drakengard.exe` through Wine instead. Real native Linux game execution remains unverified. While the game runs, the launcher minimizes, suppresses gamepad input and refuses to close. Tests use synthetic fixtures and stubs; real gameplay, Windows/Wine launch, Qt Quick GPU rendering, physical gamepads and actual saves remain unverified. CI run [51208869485](https://github.com/busya1337/Drakengard1Recompile/actions/runs/51208869485) verified launcher runtime dependencies: Windows `windeployqt` deployment and DLL checks; Linux Qt/ICU/plugins/QML staging, wrapper and clean-environment smoke test. The combined `drakengard-ci-bundle-<sha>` artifact restores executable permissions for the Linux launcher, `ps2_recomp` and wrapper.

## Build locally

Use a short ASCII path on Windows x64, an AVX2 CPU, Git, Python 3.12, LLVM-MinGW (UCRT x86_64), Ninja and CMake on PATH. Supply your own matching disc and European BIOS v2.00; preparation derives and hash-checks the four-byte MEC from BIOS ROMVER. The public profile `config/profile.json` defines expected sizes and hashes for supported inputs and derived state; it is consistency data, not authenticity. Verify your disc revision and trust the source of the profile. CMake downloads third-party dependencies. Run these commands from the checkout in PowerShell.

```powershell
git clone https://github.com/ran-j/PS2Recomp.git tools/ps2recomp
git -C tools/ps2recomp checkout --detach eb8688b2fd191129f103a39543002c005b33409c
python scripts/local_fingerprints.py enroll --iso "YOUR_ISO_PATH" --bios "YOUR_BIOS_PATH" --confirm-revision SLES-52322-1.01
python scripts/build_pal.py "YOUR_ISO_PATH" "YOUR_BIOS_PATH"
```

Replace the placeholders with the local paths to your disc image and BIOS.
Verify the disc revision independently; local fingerprints check input consistency and do not establish authenticity or revision compatibility.

### Local build kit and setup CLI

`scripts/make_build_kit.py` assembles a public kit with `source/` (including the `config/Drakengard.ini` defaults template), pinned `ps2recomp/`, `deps/raylib/`, a prebuilt recompiler and launcher, `manifest.json` hashes/PATH entries, and `THIRD_PARTY_NOTICES.txt`. Windows kits may include `deps/ffmpeg/`; packagers may supply licensed `toolchain/<name>` trees with their license files. Kit creation requires clean tracked public sources (only Python bytecode caches, `__pycache__`, `*.pyc` and `*.pyo`, are ignored by the clean check) and PS2Recomp at `eb8688b2fd191129f103a39543002c005b33409c`. It copies only tracked PS2Recomp files from that pinned clean checkout, so ignored/generated files cannot leak. The launcher rejects private directories/files, and manifest path entries must stay inside hashed toolchain trees. `--verify DIR` checks the kit manifest and hashes. Kits contain no ISO, BIOS, generated code or saves.

`scripts/local_setup.py` provides CLI setup with user-supplied `--iso`, `--bios` and `--install-dir`, using `--kit DIR` or development inputs (`--source-root`, `--launcher-dir`, `--recompiler`, `--raylib-dir`, optional `--ffmpeg-dir`); optional `--workspace` and `--jobs N` control workspace and parallelism. It revalidates cached scripts/native/profile and copied dependencies; applies the offline FFmpeg patch before digesting; preserves unified user settings and migrates legacy preferences into the new config while leaving the old install in its rollback backup; passes `--clang-bin` on Windows; and locks the workspace and install for the whole run. It validates ISO/BIOS paths and hashes, generates the MEC from BIOS during prepare, then runs prepare/translate/build/package offline, installs the launcher bundle and atomically activates the install. It rejects `boot.elf`; JSON-lines events/logs are emitted. Kit builds need no network or Git in the workspace; bundled tool paths are read from the kit manifest.

Local verification: the earlier offline Linux kit setup used private ISO/BIOS/MEC and completed prepare, translate, build, package, launcher, validate and activate from `/tmp` without network. A current `prepare_pal.py` re-run on the private ISO and BIOS generated the profile-matching `Europe.mec` (`03 06 02 00`) without a MEC input. The installed package was about 453 MB, shipped no `data/boot.elf`, and its data hashes validated. The bundled Qt launcher wrapper stayed running in a clean environment until the test timeout (rc 124). A real offline Windows cross-build setup using dev mode (`tools/env.sh`) completed all stages and produced an approximately 245 MB package with `Drakengard.exe`, launcher, Qt/FFmpeg and runtime DLLs. Synthetic Python tests cover invalid inputs, cache keys/locks, tamper rejection, symlink/hardlink output attacks and rollback. Real Windows-native setup, game run and gameplay, Wine, GPU, saves, gamepads, Windows temp-file/runner paths, and real-game runtime behavior remain unverified; the real-game runtime check was skipped. The release workflow and GitHub build-provenance attestation were verified in Actions run [51330028744](https://github.com/busya1337/Drakengard1Recompile/actions/runs/51330028744) using a test tag; its test tag/release were deleted after verification.

### Windows x64 public release kit

`scripts/make_release_kit.py` assembles `drakengard-kit-windows-x64-<version>.zip` and `SHA256SUMS` from clean tracked public source plus pinned clean PS2Recomp, raylib 5.5, a staged Windows launcher and prebuilt `ps2_recomp.exe`. It bundles the pinned LLVM-MinGW 20261215 ucrt-x86_64 subset, CMake 4.5.2, Ninja 1.13.2 (with `COPYING`), Python 3.12.10 embeddable, and FFmpeg n7.1-241205 LGPL shared. The kit adds `setup.cmd` and `Qt-LICENSE-LGPL-3.0.txt` and extends `THIRD_PARTY_NOTICES.txt`. Its wrapper uses bundled Python and forwards arguments/exit status. The builder checks extracted ZIP files against the manifest; on Windows it also runs restricted-PATH smoke tests for bundled Python `local_setup.py --help` and `setup.cmd --help`, then rechecks tree hashes.

The local Linux assembly produced an approximately 248 MB ZIP (827 MB extracted); bundled Python and `setup.cmd --help` were verified under Wine. GitHub Actions run [51330028744](https://github.com/busya1337/Drakengard1Recompile/actions/runs/51330028744) verified launcher and recompiler builds, Windows kit assembly, GitHub build-provenance attestation, and release publication (ZIP approximately 259 MB, `SHA256SUMS`, and `ps2_recomp` assets). The temporary test tag/release were deleted afterward. Windows-native full local setup, game execution and gameplay remain unverified. Manifest hashes prove consistency, not authenticity: the trusted release ZIP digest/attestation is the trust anchor.

`.github/workflows/release.yml` builds the Windows Qt 6.8.3 launcher and release kit, attests the kit with GitHub build provenance, and uploads `drakengard-kit-windows-x64`. On `v*` tags it attaches the kit ZIP, `SHA256SUMS`, and `ps2_recomp` to a GitHub Release; `workflow_dispatch` builds artifacts without publishing a release.

Linux x64 uses the same preparation and private inputs. Install a C++20 compiler, CMake, Ninja, pkg-config, OpenSSL 3, X11/GLX and raylib/FFmpeg development packages (on Debian/Ubuntu: `clang ninja-build pkg-config libssl-dev libgl1-mesa-dev libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libavcodec-dev libavformat-dev libavutil-dev libswresample-dev libswscale-dev`). Do not set `CMAKE_TOOLCHAIN_FILE`; if you previously sourced `tools/env.sh` for a Windows cross-build, use a fresh shell. Then run:

```bash
git clone https://github.com/ran-j/PS2Recomp.git tools/ps2recomp
git -C tools/ps2recomp checkout --detach eb8688b2fd191129f103a39543002c005b33409c
python3 scripts/local_fingerprints.py enroll --iso "YOUR_ISO_PATH" --bios "YOUR_BIOS_PATH" --confirm-revision SLES-52322-1.01
python3 scripts/build_pal.py "YOUR_ISO_PATH" "YOUR_BIOS_PATH"
```

The Windows cross-build uses `build/`; the native Linux build uses `build/linux` so both can coexist. The Linux GPU compute context uses a separate GLX OpenGL 4.3 core pbuffer context on the host X display; raylib opens the game window through GLFW/X11.

The local package lives in `out/Drakengard`. Keep it private. Launch `Drakengard.exe` on Windows or `Drakengard` on Linux (default); set `DRAKENGARD_LAUNCHER_WINE=1` for the optional Linux Wine path. Keep the ISO at its original path. `config/Drakengard.ini` `[Firmware] iso` points to the ISO.

Press Enter during the intro and again at the title screen. The game stream starts at 5% volume. Set `[Audio] volume` to an integer from 0 to 100 before launch. Zero and automated controller tests keep the audio device closed. Audio may break up when the guest runs slowly.

Controls include Enter for Start, WASD for movement, arrows for the D-pad and X/Z/C/V for Cross/Square/Circle/Triangle. Use a copy of an 8 MiB raw PS2 card (8,650,752 bytes including spare data) in `saves/Slot1.ps2` beside the executable. Keep backups and do not rely on this build for save progress. Never run two processes with the same writable card.

## Graphics and measurement

The default is the experimental GPU backend. The 16:9 camera and draw-distance adjustments are based on ElHecht's PAL widescreen patch. HUD and movies need separate verification.

| Observation | Result | Conditions |
| --- | --- | --- |
| GPU5 card screen | 4.74 latches/s in one logged interval | RTX 4070 Ti, OpenGL compute backend, GPU5 build |
| Subsequent GPU5 intervals | 4.68, 4.60 and 4.65 latches/s | Same run |
| Public Python checks | 156 tests passed | Local test environment |

Latch rates include repeated frames and cannot establish unique FPS or simulation speed. Concurrent system load was not recorded. These intervals do not establish a controlled CPU/GPU comparison or a gameplay benchmark. Set `DRAKENGARD_PROFILE=1` to log wall times every 60 latches.

## Settings

`config/Drakengard.ini` `[Audio] volume` accepts integers from 0 to 100 and defaults to 5. Zero keeps the audio device closed. `[Graphics] live_scale` defaults to 1. Its 2–4× replay settings apply to the explicit CPU reference backend selected with `DRAKENGARD_RENDERER=cpu`. They repeat commands and can be slow. The GPU backend does not use this scale setting. A missing user config starts from the packaged template; setup preserves non-firmware user sections on upgrades and migrates legacy controls, audio, graphics, window and save preferences. Old root settings files remain untouched in the previous-install backup.

Keyboard controls include J/L and I/K for the right stick, Q/E for L1/R1, 1/3 for L2/R2 and Backspace for Select. A connected gamepad is also supported through the host input path.

## Development

Read [PROJECT_MAP.md](PROJECT_MAP.md) and [AGENTS.md](AGENTS.md) before investigating. Use the local Graphify graph in `graphify-out` when available and current. If it is stale or absent, inspect the source directly. Graphify output is generated locally and excluded from Git.

Preparation lives in `scripts/build_pal.py`, `scripts/translate_pal.py` and related scripts. The runner overlays live in `native/runner/overlay.cmake` and `native/runner/cmake`. Fix generators or overlays so changes survive rebuilding.

GitHub CI runs preparation on Ubuntu/Windows with Python 3.10/3.13, then per-OS builds combine the launcher with native smoke/`ps2_recomp`. It also builds and uploads `canary-kit-windows-x64`, a full Windows x64 release kit named `drakengard-kit-windows-x64-canary-<sha>.zip`, assembled from that exact commit with the toolchain, bundled Python, FFmpeg, source, `setup.cmd`, canary launcher and recompiler. It can build the runner locally with the user's own ISO/BIOS; game packaging remains local because it requires private inputs. The combined `drakengard-ci-bundle-<sha>` includes this large kit along with `canary-linux-x64`, `canary-windows-x64`, MANIFEST and SHA256SUMS. The release workflow and build-provenance attestation were verified separately in run [51330028744](https://github.com/busya1337/Drakengard1Recompile/actions/runs/51330028744). Windows-native full local setup, game execution and gameplay remain unverified.

## Git workflow

Use `main` for stable releases and `develop` for integration. Keep `features` and `hotfix` as starter branches based on `develop` and `main`, respectively. Refresh each starter from its base before use. Create `feature/<short-name>` from `features` and open a pull request to `develop` for review. Create `hotfix-<short-name>` from `hotfix`, then review and merge the pull request into `main`. Merge the fix into `develop` as well. When integration is ready for release, open a pull request from `develop` to `main` for review.

Run public checks without game inputs.

```powershell
python -m unittest discover -s tests
python scripts/check_public_tree.py
```

Before publication, review the diff. ISO, BIOS, extracted game files, generated code, saves and raw traces are private. Keep local inputs and derived data out of Git, including data under `generated`, `work`, `tools`, `build` and `out`. Keep upstream attribution and the [MIT license](LICENSE).


