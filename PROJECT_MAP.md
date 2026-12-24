# Drakengard PAL RU — project map for agents

Method: [Ponytail Audit](https://github.com/DietrichGebert/ponytail/blob/main/skills/ponytail-audit/SKILL.md). The review covers building, running, graphics, and single-player saves on Windows x64. This map draws on sources, tests, and logs. A full audit of all generated functions and dependencies has not been performed.

## Data flow

| Stage | Where to look | What to verify |
|---|---|---|
| Build | scripts/build_pal.py, prepare_pal.py, translate_pal.py, pal_entries.py, pal_delay_slots.py | Open the input ISO read-only. Addresses correspond to PAL RU 1.01. Regenerate the private translation after changing the generator. Native Linux builds use build/linux; Windows cross-builds use build/. |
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

## BIOS-free startup plan

Target: Russian PAL SLES-52322 1.01 runs and clean-builds from the disc ISO alone: no BIOS ROM, BIOS-derived firmware/IOP boot bundle, MEC, or BIOS module byte arrays. Keep GPU unchanged. Chosen design: **native C++ HLE**, zero IOP MIPS execution. Never run `IopCpuCore`, `drakengard_strict_iop`, `IopBoot`, `BootstrapSession`'s MIPS engine, guest MIPS IRX providers (BIOS/project/disc), or upstream `IopSubsystem`'s `IopEmulator`. EE game logic is statically recompiled C++ running as native x86-64.

1. **DONE — private reference** (`7d8f471`; prerequisite `35ce02e` fixes Wine's `GSCpuBackend` TLS alignment fault). Default-off `DRAKENGARD_BIOS_TRACE` and `scripts/capture_bios_reference.py` verified on headless X/Wine. Deterministic through BOOTEND #2: `iop-rom-entry` step 7801492, post-reboot BOOTEND `begin` 14818061, SMFLAG `0 -> 0x10000 -> 0x50000`. Three BOOTEND-2 captures (`close_reason=1`) compare `equal=True`; BOOTEND-1 captures also compare equal. Trace-off creates no trace and hits identical milestones. Save parity requires a real fixture and reference success. Oracle data stays in ignored `work/`; llvmpipe is not hardware-GPU/FPS evidence.

2. **Native EE SIF/DMA and startup.** Run `PS2Runtime` with `strictIopActive()==false`; no IOP/firmware entry calls. Replace `invokeFirmwareSifSyscall` with shared native SIF/DMA state. Implement `0x6B` stop (CHCR/QWC zero, preserve `$v0`), `0x76` `DmaStat` (-1 complete, >=0 pending, real IDs), `0x77` validated 16-byte `SetDma` descriptors/delivery, and `0x78` receive arm (SIF0 CHCR `0x184`, QWC zero) plus observed SIF1 tags. Model DMAE, SIF0/SIF1 channels, D_CTRL, D_STAT causes 5/6, and SIF kernel registers in the same state. Reproduce SMFLAG; publish receiver-ready `0x20000`, command address via `GetReg(2)` (destination `0x1e340`), `GetReg(4)` readiness flags, and write-one-to-clear. Guard upstream `IopSubsystem` from all `IopEmulator` use: HLE-only `loadModule`/route rebuild, reject/unhandle buffer loads, no-op `runEeCycles`, and never throw from `noexcept` methods. **Pass:** Python/native CTests cover every transition; live Wine startup without strict IOP or firmware lift passes SIF init and ROM-load stages, reporting unknowns.

3. **Native reboot and RPC.** Make `rebootIop` reset native `SifChannel`, bindings, copies, flags, and DMA, then permit DMA. Never activate cooperative IOP or execute IOPBOOT/UDNL. Route module-load syscalls to pure C++ HLE registration and RPC Bind/Call to native services: retain `FileIoRpc`/`CdvdRpc`, add observed memory-card, pad, audio/libsd, mcserv, and dbcman handlers. Unknown SID/functions fail with logged identifiers, never invented success. **Pass:** verified post-reboot SIF/DMA round-trips: after reset and SIF re-init, `SetDma`/`SetDChain` replies deliver and cause-5 interrupt path works; readiness/SMFLAG matches expected command-ready `0x20000` and boot-ready `0x40000`/`0x50000` mask bits. Also require native-only title and controller response, every SID/call accounted for, and parity with reference checkpoints. Test sound-disabled with isolated cards; processes never share writable cards.

4. **Strip firmware from build/package/launch.** Enroll only ISO-derived `iso`, `elf`, `kernel_image`; remove BIOS keys. Remove BIOS/MEC/ROMFS prep, `firmware-005` translation/stale-file detection, and strict-IOP runner engine; retain native EE IPU/INTC. Update launch/config/package scripts and README. Package only ELF/executable/DLL/config, never BIOS/MEC/boot plan. **Pass:** fresh ISO-only checkout builds and launches to title with input; package/executable contain no BIOS/MEC or `firmware-005` units.

5. **Parity and cleanup.** Compare ISO-only output with Milestone 1 checkpoints on identical inputs; native builds execute no guest MIPS instructions, so compare observable states, SIF flags, RPC results, and screen/input checkpoints, not guest instruction counts. Check controller/cards against reference with separate card copies. Run Python tests, relevant native CTests/CI, `scripts/check_public_tree.py`, and manual diff review. **Pass:** parity required at startup, reboot/SIF-ready, title-screen, and controller-input checkpoints; genuine mismatches block pass unless separately justified and verified against a higher-level reference. List mission transition and save/reload as unverified, not passed; do not claim saves work when reference fails.
