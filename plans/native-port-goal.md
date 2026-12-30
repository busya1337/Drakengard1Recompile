# Goal: a fully native PC port of Drakengard

The game must build and run without a model of PS2 hardware or system software. Preserve the rules, timing, content, and observable behavior of PAL RU SLES-52322 1.01. During the migration, use recompilation and PS2 compatibility to move and verify one subsystem at a time.

## What the finished port requires

- **Build:** Compile PC sources without PS2Recomp, the PS2 SDK, the original ELF, a BIOS, a disc image, or code generation from game binaries. Game code must be independent of MIPS register state, the guest ABI, and PS2 addresses. This includes code that already compiles as C++.
- **Runtime:** A clean machine needs only the executable, native libraries, configuration, and prepared assets. The game, launcher, updater, and installation repair process must work without the ISO, `boot.elf`, a memory card, virtual PS2 devices, or migration tools.
- **Assets:** The working assumption is that users supply the original game content. A separate importer extracts and converts assets from the ISO, checks package integrity, and reports missing resources. The resulting installation must be portable without the image or importer. Keep original game content out of public releases.

## Replacements and removal criteria

| Dependency | Native replacement | When to remove the old path |
|---|---|---|
| Emotion Engine (EE), registers, guest RAM, calls by address | Typed functions, objects, identifiers, and native memory management | All reachable handlers, scripts, and dispatch tables have been ported. Scenes run without an EE context. |
| PS2 scheduler, timers, VBlank, interrupts | Simulation steps, a game clock, events, and task completions | Identical input produces the same events at the same steps across presentation rates, with graphics disabled, and after pausing. |
| IOP, SIF/RPC, DMA, CDVD, logical sector numbers (LSNs) | Native service calls, a read queue, and an asset catalog | Loading, streaming, transitions, and error handling work without emulated disc access or transport. |
| SIO2, PAD, memory card | OS input, native saves, and settings | Menus, combat, device reconnection, saving, restarting, and reloading work without virtual devices. |
| VU0/VU1, VIF, GIF, GS, VRAM addresses | CPU gameplay calculations; GPU scene processing, geometry, animation, textures, effects, and UI | Every scene exposes the required source data. Captures verify the output with VU microprograms and GS commands removed. |
| SPU2, IPU, and their transfer channels | Native mixer, decoders, and audio/video synchronization | Playback, looping, pause, skipping movies, and returning to gameplay have been verified. |

## Migration sequence

1. Inventory dependencies at each call site. Record the caller, values read or modified, when the result becomes visible to the game, and how to reproduce the call. Flag absolute addresses embedded in data and scripts. A trace of one mission cannot establish full coverage.
2. Run an end-to-end test in a separate native build: load a prepared asset by ID, display it, and respond to input without starting the EE. Inspect build dependencies and the files actually opened at runtime.
3. Port complete scenarios in order: menu → load save → enter a scene → combat → mission transition → save and restart. Give each piece of state one owner. Keep temporary adapters in the legacy runner and PS2 headers out of native modules.
4. Build each scenario with its legacy path excluded. Compare events, game state, and matching frames against the reference. Record any call to a missing service as unfinished work. Stubs do not satisfy the removal criteria.
5. Test full playthroughs, branches, endings, and optional modes. Build and launch on clean Windows and Linux systems without the PS2Recomp tree or private intermediate files. Remove transitional dependencies from distributed packages and mandatory CI jobs.

Related plans: [Threading architecture](threading-architecture.md) · [Unpacked files and asset loading](unpacked-filesystem-plan.md)
