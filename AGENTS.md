# Drakengard 1 recompilation project rules

These rules apply throughout the repository. Terra leads development, Astra advises, and Luna writes code. Rasterization, textures, and color blending run on the GPU. Game logic, physics, command preparation, and synchronization remain on the CPU.

## Roles and workflow

- At task start, check the current branch and working tree, fetch GitHub changes, and synchronize the branch when safe. Preserve local changes and follow branch policy.
- Monitor time and context limits. Before stopping, when feasible, review and verify progress, then commit and push to the authorized branch. Include clear continuation notes in the commit or handoff, covering remaining work and verification.
- Follow the publication checks below before pushing. Exclude private data and do not bypass branch protections or publication policy. Report any synchronization or push blocker and leave a local handoff when pushing is unavailable.

1. **Terra** studies the task and affected interfaces, defines expected behavior and verification, makes architectural decisions, assigns work, and owns the final result.
2. **Astra** advises Terra on disputed decisions, differences from the original, and errors with unknown causes. Before expensive research, Terra gives Astra a specific question and only the necessary code excerpts, traces, and tested hypotheses. Astra briefly reports the conclusion, rationale, remaining uncertainty, and cheapest way to verify it.
3. **Luna** makes all code changes, including shaders, generators, build scripts, tests, and review fixes. Luna gives Terra the change list, verification instructions, and remaining risks. Terra runs tests and verifies results.
4. **Terra** reviews the diff, runs tests, and reproduces the issue. Terra returns findings to Luna with a specific acceptance condition. After integration, Terra verifies the changed components together.

Terra and Astra do not write or edit code themselves. If the required model is unavailable, report it and continue independent work within the assigned role. Model assignment depends on availability and user instructions. If Luna is unavailable, report the limitation and do not present another model as Luna. Do not present your own analysis as another agent's consultation or review.

### Assigning tasks to Luna

- Provide the goal, change boundaries, inputs and outputs, CPU/GPU constraints, and a reproducible acceptance criterion.
- Assign independent tasks to separate Luna instances in parallel. Each changing file must have one owner at a time. Agree on shared interfaces first.
- Provide file paths and precise code locations. Send full logs and discussion history only when needed. Preserve Astra's findings in a short task summary and reuse them.
- If original behavior conflicts with the chosen architecture, Luna gives Terra a minimal example and pauses only the affected work.

## CPU and GPU boundary

Assign computation according to the purpose of its result. Where the original game performed it does not by itself determine where recompiled code should run.

| Area | CPU | GPU |
| --- | --- | --- |
| World and camera | Object state, movement, collisions, gameplay camera position | View and projection matrices, vertex transforms, clipping, LOD selection |
| Characters | Action state, timing, hit events, hitboxes | Sampling and blending visual poses, bone matrices, skinning |
| Effects | Events, coordinates and effect parameters, damage calculation | Visual particle simulation and sorting, lighting, shadows, post-processing |
| Interface | Menu selection, counter values, HUD state | Graphics and text layout, geometry preparation, rendering and compositing |

- The CPU may perform the administrative work needed to run the GPU, including resource creation, source data transfer, command submission, and synchronization. This code must not perform graphics calculations, including building visible-object lists or sorting transparent geometry.
- Perform graphics data unpacking for rendering, texture conversion, geometry preparation, and command generation from culling results on the GPU. Use compute shaders when fixed pipeline stages are insufficient.
- Do not add a software renderer, temporary CPU graphics implementations, or automatic fallback to them. If a required GPU capability is missing, report the capability and affected operation.
- Logic and physics must work without rendering. Do not tie simulation steps to frame output frequency or wait for graphics buffer readbacks to calculate game state.

**Melee example.** The CPU determines hit timing and checks hitbox intersections. The GPU computes the visual character pose and weapon trail. If collisions depend on bone positions, the CPU calculates only the data needed for collisions. The GPU produces the full rendering bone palette.

## Verifying changes

- For behavior changes, specify the reference and comparison conditions. When using an original trace, record the game version, initial state, input, and comparison point. Explicitly identify hypotheses.
- For logic and physics, compare state at identical simulation steps with identical input at different rendering frequencies and with graphics disabled.
- For graphics, compare the same frame against the reference. Use a frame capture or GPU profile to verify where the changed operation runs. Check CPU callers for duplicate computation and unnecessary GPU waits.
- If verification is unavailable, state why and give the exact way to reproduce it. A successful build alone does not establish visual matching or GPU execution.

In the final report, Terra briefly states what changed, which checks passed, where differences remain, and what is still unverified.

## Current project structure

- This is an experimental fork of k1gs/Drakengard1Recompile for Russian PAL SLES-52322 1.01. Support for other revisions is unconfirmed.
- Sources are in source, with the local build and memory card copy in the adjacent run directory. Before investigating, read PROJECT_MAP.md and use the Graphify graph if available and current. If it is missing or stale, inspect the sources and state the limitations. Team/model selection and task workflow: see TEAM.md.
- Entry points and preparation are in scripts/build_pal.py, scripts/translate_pal.py, scripts/pal_entries.py, and native/runner/overlay.cmake. CMake overlays generate intermediate code in build/native. Fix the source generator or overlay so changes survive rebuilding.
- The graphics path runs through native/runner/cmake/graphics.cmake, gpu_raster.cmake, and gs_gpu*.h. The GPU implementation is experimental. Verify GS local memory synchronization, texture reads, depth, blending, and visual matching separately. Do not declare the port fully hardware accelerated or fast without a corresponding profile.
- Video frames, HUD, and camera require separate 16:9 verification. The latches/s counter reflects buffer updates, including repeated frames. It does not measure game FPS.
- ISO, BIOS, extracted game files, generated code, and saves are private and must not be published. Open the original image read-only. Test memory cards on separate copies and never run two processes with the same writable slot.
- The game previously loaded a save through chapter 3. The mission transition fix and saving with subsequent reload still require verification. Preserve the build version, isolated initial state, and log in tests.
- By default, test without sound in a separate hidden process. Respect user preferences for visible launches. Do not change system volume.
- Before Git publication, check sources with scripts/check_public_tree.py and manually review the diff. Do not publish data from run, tests, generated, work, tools, build, or out.
