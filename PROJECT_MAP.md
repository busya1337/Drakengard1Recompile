# Drakengard PAL RU — project map for agents

Method: [Ponytail Audit](https://github.com/DietrichGebert/ponytail/blob/main/skills/ponytail-audit/SKILL.md). The review covers building, running, graphics, and single-player saves on Windows x64. This map draws on sources, tests, and logs. A full audit of all generated functions and dependencies has not been performed.

## Data flow

| Stage | Where to look | What to verify |
|---|---|---|
| Build | scripts/build_pal.py, prepare_pal.py, translate_pal.py, pal_entries.py, pal_delay_slots.py | Open input ISO and BIOS files read-only. Addresses correspond to PAL RU 1.01. Regenerate the private translation after changing the generator. Native Linux builds use build/linux; Windows cross-builds use build/. |
| Integration | native/runner/overlay.cmake and native/runner/cmake | Overlays apply to a fixed PS2Recomp version. Manual edits to build/native disappear on rebuild. |
| Launch | native/runner/main.cpp, verify_input.cpp | Drakengard.ini beside the executable, image verification, EE and IOP startup. |
| CPU | native/runner/iop_boot.cpp, iop_bridge.cpp, cmake/scheduler.cmake, native/iop_probe/bare_call.h | EE executes game logic. IOP services devices. Do not skip interrupts, DMA, or audio sample boundaries. |
| Graphics commands | native/runner/cmake/vu_micro.cmake, graphics.cmake, gpu_raster.cmake | VU and GIF transmit GS commands. Trace the packet to SubmitImmediate and check buffer clearing separately. |
| GPU | native/runner/gs_gpu_context.h, gs_gpu_wgl.h, gs_gpu_glx.h, gs_gpu_bridge.h, gs_gpu.h, gs_gpu_shader.h | WGL (Windows) or GLX (Linux) creates a separate OpenGL 4.3 context. The queue collects commands and the compute shader updates GS memory. Verify synchronization with texture reads and CPU transfers. |
| Display | native/runner/gs_live_presenter.h, cmake/dispatch.cmake | Output uses raylib. The historical 2–4× mode repeats commands. Repeated rendering does not establish a speedup. |
| Controller and audio | native/runner/host_pad_input.cpp, host_audio_output.cpp | Automated tests use an input file and disable audio output. Normal launches read volume.txt. |
| Memory card | native/iop_probe/ps2_memory_card.h, card_image_write.h | Use a separate copy for each test. Do not use a live slot or transfer game data into Git. |

## Verification priorities

1. Compare the path from autoload through chapter 3 and into a mission against the reference build. Check stack balance at transition 0x130820.
2. Confirm that the GPU renders a frame without software rasterization. Compare text, colors, depth, alpha blending, and video frames. Stop the test on failure.
3. Measure the cost of transferring 4 MiB of GS memory during synchronization, packet count, and wait time. Measure unique frames and game logic speed separately.
4. Verify saving and reloading on a memory card copy. Run tests, IOP checks, and scripts/check_public_tree.py before publication.

Publish only reviewed Git content. The adjacent run and tests directories contain private data. Within the repository, generated, work, tools, build, and out are private.
