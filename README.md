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
| Checks | Current Python suite contains 83 tests | Full runtime and visual validation remain ongoing |

The GPU path is experimental. GPU execution alone does not establish a performance improvement or visual equivalence. The title's latch counter counts buffer updates, including repeats, and does not measure game FPS. Stable 60 FPS and sustained gameplay are unverified.

## Build locally

Use a short ASCII path on Windows x64, an AVX2 CPU, Git, Python 3.12, LLVM-MinGW (UCRT x86_64), Ninja and CMake on PATH. Supply your own matching disc and European BIOS v2.00 with a four-byte MEC companion. CMake downloads third-party dependencies. Run these commands from the checkout in PowerShell.

```powershell
git clone https://github.com/ran-j/PS2Recomp.git tools/ps2recomp
git -C tools/ps2recomp checkout --detach eb8688b2fd191129f103a39543002c005b33409c
python scripts/local_fingerprints.py enroll --iso "YOUR_ISO_PATH" --bios "YOUR_BIOS_PATH" --confirm-revision SLES-52322-1.01
python scripts/build_pal.py "YOUR_ISO_PATH" "YOUR_BIOS_PATH" "YOUR_MEC_PATH"
```

Replace the three placeholders with the local paths to your disc image, BIOS and MEC companion, respectively.
Verify the disc revision independently before enrollment. Local fingerprints check input consistency across builds and do not establish revision compatibility. Enrollment creates a private local manifest and refuses to overwrite an existing one.

Linux x64 uses the same preparation and private inputs. Install a C++20 compiler, CMake, Ninja, pkg-config, OpenSSL 3, X11/GLX and raylib/FFmpeg development packages (on Debian/Ubuntu: `clang ninja-build pkg-config libssl-dev libgl1-mesa-dev libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libavcodec-dev libavformat-dev libavutil-dev libswresample-dev libswscale-dev`). Do not set `CMAKE_TOOLCHAIN_FILE`; if you previously sourced `tools/env.sh` for a Windows cross-build, use a fresh shell. Then run:

```bash
git clone https://github.com/ran-j/PS2Recomp.git tools/ps2recomp
git -C tools/ps2recomp checkout --detach eb8688b2fd191129f103a39543002c005b33409c
python3 scripts/local_fingerprints.py enroll --iso "YOUR_ISO_PATH" --bios "YOUR_BIOS_PATH" --confirm-revision SLES-52322-1.01
python3 scripts/build_pal.py "YOUR_ISO_PATH" "YOUR_BIOS_PATH" "YOUR_MEC_PATH"
```

The Windows cross-build uses `build/`; the native Linux build uses `build/linux` so both can coexist. The Linux GPU compute context uses a separate GLX OpenGL 4.3 core pbuffer context on the host X display; raylib opens the game window through GLFW/X11.

The local package lives in `out/Drakengard`. Keep it private. Launch `Drakengard.exe` on Windows or `Drakengard` on Linux with the ISO at its original path. The second line of `Drakengard.ini` points to the ISO.

Press Enter during the intro and again at the title screen. The game stream starts at 5% volume. Set `volume.txt` to an integer from 0 to 100 before launch. Zero and automated controller tests keep the audio device closed. Audio may break up when the guest runs slowly.

Controls include Enter for Start, WASD for movement, arrows for the D-pad and X/Z/C/V for Cross/Square/Circle/Triangle. Use a copy of an 8 MiB raw PS2 card (8,650,752 bytes including spare data) in `saves/Slot1.ps2` beside the executable. Keep backups and do not rely on this build for save progress. Never run two processes with the same writable card.

## Graphics and measurement

The default is the experimental GPU backend. The 16:9 camera and draw-distance adjustments are based on ElHecht's PAL widescreen patch. HUD and movies need separate verification.

| Observation | Result | Conditions |
| --- | --- | --- |
| GPU5 card screen | 4.74 latches/s in one logged interval | RTX 4070 Ti, OpenGL compute backend, GPU5 build |
| Subsequent GPU5 intervals | 4.68, 4.60 and 4.65 latches/s | Same run |
| Public Python checks | 83 tests passed with Clang available after fingerprint changes | Local test environment |

Latch rates include repeated frames and cannot establish unique FPS or simulation speed. Concurrent system load was not recorded. These intervals do not establish a controlled CPU/GPU comparison or a gameplay benchmark. Set `DRAKENGARD_PROFILE=1` to log wall times every 60 latches.

## Settings

The `volume.txt` file beside the executable accepts integers from 0 to 100 and defaults to 5. Zero keeps the audio device closed. The `gs-live-scale.txt` file defaults to 1. Its 2–4× replay settings apply to the explicit CPU reference backend selected with `DRAKENGARD_RENDERER=cpu`. They repeat commands and can be slow. The GPU backend does not use this scale setting.

Keyboard controls include J/L and I/K for the right stick, Q/E for L1/R1, 1/3 for L2/R2 and Backspace for Select. A connected gamepad is also supported through the host input path.

## Development

Read [PROJECT_MAP.md](PROJECT_MAP.md) and [AGENTS.md](AGENTS.md) before investigating. Use the local Graphify graph in `graphify-out` when available and current. If it is stale or absent, inspect the source directly. Graphify output is generated locally and excluded from Git.

Preparation lives in `scripts/build_pal.py`, `scripts/translate_pal.py` and related scripts. The runner overlays live in `native/runner/overlay.cmake` and `native/runner/cmake`. Fix generators or overlays so changes survive rebuilding.

GitHub Actions runs the public Python tests, native smoke tests and pinned recompiler build on Linux and Windows. Game packaging is not run there because it requires private inputs and must stay local.

## Git workflow

Use `main` for stable releases and `develop` for integration. Keep `features` and `hotfix` as starter branches based on `develop` and `main`, respectively. Refresh each starter from its base before use. Create `feature/<short-name>` from `features` and open a pull request to `develop` for review. Create `hotfix-<short-name>` from `hotfix`, then review and merge the pull request into `main`. Merge the fix into `develop` as well. When integration is ready for release, open a pull request from `develop` to `main` for review.

Run public checks without game inputs.

```powershell
python -m unittest discover -s tests
python scripts/check_public_tree.py
```

Before publication, review the diff. ISO, BIOS, extracted game files, generated code, saves and raw traces are private. Keep local inputs and derived data out of Git, including data under `generated`, `work`, `tools`, `build` and `out`. Keep upstream attribution and the [MIT license](LICENSE).


