# Development roadmap

The target is the Russian PAL SLES-52322 1.01 Windows build. Other revisions remain unverified. Phases are ordered by dependency, with independent investigations possible where evidence is available.

## 1. Reproducible inputs and baseline

- Enroll locally owned ISO and BIOS fingerprints and verify the MEC companion. Keep inputs read-only and manifests private.
- Record the source commit, toolchain, dependency revision, build configuration, local input hashes and isolated card copy for each run.
- Acceptance requires repeatable preparation and build from the documented inputs, passing public checks, and no private files in the reviewed Git tree.

## 2. Mission transition and saves

- The private `tests/cpu_mission17` run reached the Chapter 3 Verse 2 aerial scene with dragon, radar and objective using an earlier CPU reference build with the stack delay fix and a separate card. Cross input reached SIO2 and the reticle appeared visually.
- Movement, combat, GPU mission transition and save writes remain unverified. The CPU reference observation does not establish sustained gameplay.
- Reproduce the transition with a copied card, fixed inputs and recorded simulation checkpoints. Check stack balance near 0x130820 and the delayed stack adjustments at split boundaries. Preserve the failing and corrected logs privately.
- Acceptance requires repeatable passage into the mission without a crash and matching state at the comparison point against the reference where available. Record any remaining differences and assumptions.
- Save to a separate card copy, exit, then reload in a fresh process. Verify the saved state and card integrity. Never share a writable card between processes.

## 3. GPU correctness

- Verify GS memory synchronization and CPU transfers, texture reads, depth, blending, clipping and command ordering with targeted captures.
- Compare identical frames with the reference, documenting differences in text, textures, HUD and video separately.
- Acceptance requires evidence of GPU execution and matching results for each tested operation. Keep logic and physics independent of rendering.

## 4. Measure performance

- The observed GPU5 card screen ran around 4.7 latches/s. Latches include repeats and do not measure game FPS. This observation is not a controlled benchmark.
- Profile wall time, simulation steps, unique presented frames, GPU dispatch and waits, GS memory transfers and audio underruns under recorded conditions.
- Acceptance requires repeatable measurements at identical checkpoints with build, hardware and load recorded. Use the results to prioritize bottlenecks.

## 5. Simulation and presentation timing

- Investigate a 60 FPS presentation target while preserving original simulation timing and audio behavior.
- Compare identical input at identical simulation steps across different rendering rates and with rendering disabled. Verify continuous audio and input timing during sustained play.
- Acceptance requires stable measured presentation on documented hardware and unchanged simulation outcomes. Report remaining timing or audio differences.

## 6. Widescreen and visual review

- Validate 16:9 camera framing, draw distance, textures, HUD placement and movie presentation independently.
- Acceptance requires matching reference captures at defined scenes, correct aspect ratios and no newly visible clipping or texture corruption.

## 7. QA and integration

- Maintain synthetic regression tests for generators and runtime fixes. The current baseline is 80 tests. Run public checks without game inputs in CI.
- Maintain a private manual checklist for startup, chapter loading, mission transition, gameplay, saving and reloading, audio and visuals. Record build and input conditions with results.
- Use `main` for stable releases and `develop` for integration. Refresh `features` from `develop` and branch `feature/<short-name>` for reviewed pull requests to `develop`. Refresh `hotfix` from `main` and branch `hotfix-<short-name>` for reviewed fixes to `main`, then merge fixes into `develop`.
- Acceptance requires passing CI, review of the public tree and documented remaining limitations before a release pull request from `develop` to `main`.
