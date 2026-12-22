# Drakengard PAL RU — project map for agents

Method: [Ponytail Audit](https://github.com/DietrichGebert/ponytail/blob/main/skills/ponytail-audit/SKILL.md). The review covers building, running, graphics, and single-player saves on Windows x64. This map draws on sources, tests, and logs. A full audit of all generated functions and dependencies has not been performed.

## Data flow

| Stage | Where to look | What to verify |
|---|---|---|
| Launcher | native/launcher/GameConfig.*, Verification.*, Launcher.*, LauncherController.*, qml/, input/ | Qt 6 C++20/QML setup and launch flow. `Drakengard.ini` belongs beside the executable; UI preferences are in `config/launcher.ini`. Configure-time expected fingerprints come from private `work/fingerprints.json` and companion files; without them public builds must refuse launches. Windows launches `Drakengard.exe`; Linux uses Wine, with native Linux launch explicitly opt-in and unverified. |
| Build | scripts/build_pal.py, prepare_pal.py, translate_pal.py, pal_entries.py, pal_delay_slots.py | Open input ISO and BIOS files read-only. Addresses correspond to PAL RU 1.01. Regenerate the private translation after changing the generator. |
| Integration | native/runner/overlay.cmake and native/runner/cmake | Overlays apply to a fixed PS2Recomp version. Manual edits to build/native disappear on rebuild. |
| Launch | native/runner/main.cpp, verify_input.cpp | Drakengard.ini beside the executable, image verification, EE and IOP startup. |
| CPU | native/runner/iop_boot.cpp, iop_bridge.cpp, cmake/scheduler.cmake, native/iop_probe/bare_call.h | EE executes game logic. IOP services devices. Do not skip interrupts, DMA, or audio sample boundaries. |
| Graphics commands | native/runner/cmake/vu_micro.cmake, graphics.cmake, gpu_raster.cmake | VU and GIF transmit GS commands. Trace the packet to SubmitImmediate and check buffer clearing separately. |
| GPU | native/runner/gs_gpu_context.h, gs_gpu_wgl.h, gs_gpu_bridge.h, gs_gpu.h, gs_gpu_shader.h | WGL creates a separate context. The queue collects commands and the compute shader updates GS memory. Verify synchronization with texture reads and CPU transfers. |
| Display | native/runner/gs_live_presenter.h, cmake/dispatch.cmake | Output uses raylib. The historical 2–4× mode repeats commands. Repeated rendering does not establish a speedup. |
| Controller and audio | native/runner/host_pad_input.cpp, host_audio_output.cpp | Automated tests use an input file and disable audio output. Normal launches read volume.txt. |
| Memory card | native/iop_probe/ps2_memory_card.h, card_image_write.h | Use a separate copy for each test. Do not use a live slot or transfer game data into Git. |
| Launcher tests | native/launcher/tests and native/launcher/input | Run CMake build and CTest; includes config, verification, launcher, UI smoke, no-private-fingerprint configure and gamepad mapper tests. CI has Ubuntu/Windows jobs, not yet verified on GitHub. |

## Verification priorities

1. Compare the path from autoload through chapter 3 and into a mission against the reference build. Check stack balance at transition 0x130820.
2. Confirm that the GPU renders a frame without software rasterization. Compare text, colors, depth, alpha blending, and video frames. Stop the test on failure.
3. Measure the cost of transferring 4 MiB of GS memory during synchronization, packet count, and wait time. Measure unique frames and game logic speed separately.
4. Verify saving and reloading on a memory card copy. Run tests, IOP checks, and scripts/check_public_tree.py before publication.
5. Launcher: test fail-closed configuration without private `work/`, then verify real Windows/Wine launch, Qt Quick rendering and physical gamepad behavior separately; current tests use synthetic fixtures/stubs.

Publish only reviewed Git content. The adjacent run and tests directories contain private data. Within the repository, generated, work, tools, build, and out are private.
