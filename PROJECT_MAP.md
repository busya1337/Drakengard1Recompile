# Drakengard PAL RU — project map for agents

Method: [Ponytail Audit](https://github.com/DietrichGebert/ponytail/blob/main/skills/ponytail-audit/SKILL.md). The review covers building, running, graphics, and single-player saves on Windows x64. This map draws on sources, tests, and logs. A full audit of all generated functions and dependencies has not been performed.

## Data flow

| Stage | Where to look | What to verify |
|---|---|---|
| Build | scripts/build_pal.py, prepare_pal.py, translate_pal.py, pal_entries.py, pal_delay_slots.py | Open input ISO and BIOS files read-only. Addresses correspond to PAL RU 1.01. Regenerate the private translation after changing the generator. |
| Integration | native/runner/overlay.cmake and native/runner/cmake | Overlays apply to a fixed PS2Recomp version. Manual edits to build/native disappear on rebuild. |
| Launch | native/runner/main.cpp, verify_input.cpp | Drakengard.ini beside the executable, image verification, EE and IOP startup. |
| CPU | native/runner/iop_boot.cpp, iop_bridge.cpp, cmake/scheduler.cmake, native/iop_probe/bare_call.h | EE executes game logic. IOP services devices. Do not skip interrupts, DMA, or audio sample boundaries. |
| Graphics commands | native/runner/cmake/vu_micro.cmake, graphics.cmake, gpu_raster.cmake | VU and GIF transmit GS commands. Trace the packet to SubmitImmediate and check buffer clearing separately. |
| GPU | native/runner/gs_gpu_context.h, gs_gpu_wgl.h, gs_gpu_bridge.h, gs_gpu.h, gs_gpu_shader.h | WGL creates a separate context. The queue collects commands and the compute shader updates GS memory. Verify synchronization with texture reads and CPU transfers. |
| Display | native/runner/gs_live_presenter.h, cmake/dispatch.cmake | Output uses raylib. The historical 2–4× mode repeats commands. Repeated rendering does not establish a speedup. |
| Controller and audio | native/runner/host_pad_input.cpp, host_audio_output.cpp | Automated tests use an input file and disable audio output. Normal launches read volume.txt. |
| Memory card | native/iop_probe/ps2_memory_card.h, card_image_write.h | Use a separate copy for each test. Do not use a live slot or transfer game data into Git. |

## Verification priorities

1. Compare the path from autoload through chapter 3 and into a mission against the reference build. Check stack balance at transition 0x130820.
2. Confirm that the GPU renders a frame without software rasterization. Compare text, colors, depth, alpha blending, and video frames. Stop the test on failure.
3. Measure the cost of transferring 4 MiB of GS memory during synchronization, packet count, and wait time. Measure unique frames and game logic speed separately.
4. Verify saving and reloading on a memory card copy. Run tests, IOP checks, and scripts/check_public_tree.py before publication.

Publish only reviewed Git content. The adjacent run and tests directories contain private data. Within the repository, generated, work, tools, build, and out are private.

## BIOS-free startup plan

Target: Russian PAL SLES-52322 1.01, booted and clean-built from the user's ISO alone. The distributable must contain no embedded ROM, BIOS-derived firmware or bundle, or MEC. Keep the existing GPU path unchanged. The observed inventory is 29 IOP modules: 16 in disc IOPRP280.IMG (including SYSMEM and LOADCORE), 13 currently ROM-only, plus ROM IOPBTCONF. This is an inventory, not evidence that every module is required; replace behavior only when observed as needed.

1. **Capture a private reference.** `DRAKENGARD_BIOS_TRACE` opts into a private binary trace; it is off by default. Epochs are 0 passive setup, 1 initial SYSMEM, 2 LOADCORE, 3 guest reboot, and 4 post-reboot runtime. Trace-on/off equivalence must be verified in two real runs before relying on observations. Keep traces and extracted data private. **Pass:** the same reference setup can be replayed and compared at defined startup checkpoints without publishing BIOS material.

2. **Early feasibility gate.** Build a ROM-free spike around disc SYSMEM/LOADCORE and project-owned guest ABI providers. Before broad service work, prove linking, guest exception-vector behavior, syscall return, and a timer IRQ that wakes a blocked thread. **Pass:** all four behaviors work without ROM access and match the reference at the corresponding checkpoints. If any fails, stop and reassess the approach; do not mask it with fake success or scale the implementation prematurely.

3. **Replace EE firmware dependencies.** Implement native equivalents for init at 0x80006240 and syscalls stop 0x6B, DmaStat 0x76, SetDma 0x77, and SetDChain 0x78, reusing `EeSifDma` and `iop_bridge`. Keep game ELF kernel patches separate. **Pass:** compare IDs, status, transferred bytes, and IRQ ordering against the reference, including blocked/woken cases.

4. **Replace required IOP boot behavior.** Supply only observed required IOP services and IOPBTCONF behavior; model UDNL/IOPBOOT reboot. Decouple ROM PC assumptions in `bare_call.h` and `execution_budget.h`, and CDVD DMA availability from UDNL verification in `bootstrap_session.h`. Model CDVD S-command 03/00 through a virtual-drive profile independently of MEC. **Pass:** both guest BOOTEND edges occur, bounds are enforced, SIF round-trips after reboot, unknown requests fail explicitly, and startup needs no ROM/MEC.

5. **Remove enrollment and packaging dependencies.** Update enrollment, prepare/build/translate/overlay flow, and `native/runner/main.cpp` plus its INI/package/run path. Do not auto-detect stale firmware-005. Retain ISO/ELF guards and document the ISO-only contract. **Pass:** a clean build and launch use only the authorized ISO and project-owned code, with no generated firmware input or hidden fallback.

6. **Verify end to end.** Add synthetic Python/native smoke coverage for success and failure paths. Then run an isolated empty clean build and launch; compare title and inputs. **Hard pass gates:** clean build from ISO only without BIOS/MEC, boot to title screen, controller input response, and parity with reference on observed milestones. Save loading (Chapter 3) and save/reload are tested only when a real save fixture is explicitly provided, and only for parity with the reference build; do not claim saves work if the reference also fails. No real Chapter 3 save fixture is currently present; only blank synthetic test cards are available. Mission transition remains separately unverified.
