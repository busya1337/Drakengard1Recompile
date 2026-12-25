# Team and Workflow (opencode-only)

Use this when the local model is unavailable (`qwen`/llama.cpp broken) and GPT is rate-limited (do not use `openai/gpt-*`, including `gpt-6-luna`, by default).

## Team

| Role | How to invoke | Model | Purpose |
|---|---|---|---|
| **Terra** (lead/architect/review/integration) | main agent | `opencode-go/iceman-contributor-free` (0$) | Goal, scope, acceptance criteria, task breakdown, diff review, final report. Does not write code. |
| **Astra** (consultant, read-only) | subagent `astra` | `opencode-go/gemini-4-argon` `high` | Narrow question for an unclear cause or original-vs-port mismatch. 1 question + minimal context + tested hypotheses. Expensive — use sparingly. |
| **Luna-main** (primary coder) | subagent `general` + `model="opencode-go/minimax-m4#high"` | `opencode-go/minimax-m4` | Features/fixes in C++/CMake/Python/shaders across several files. |
| **Luna-fast** (quick edits) | subagent `haiku` | `opencode-go/claude-haiku-5-5` `medium` | Small fixes, tests, regeneration, changes from a ready plan. |
| **Luna-cheap** (routine) | subagent `general` + `model="opencode-go/deepseek-v4.1-flash#high"` | `opencode-go/deepseek-v4.1-flash` | Mechanical/repetitive edits, draft tests. |
| **Explore** (search) | subagent `explore` | default | Broad codebase/pattern search (read-only). |

Fallbacks (if primary unavailable): `opencode-go/step-5#high` → `opencode-go/kimi-k3.2-flash#high` → `opencode-go/beam-contributor` (0$) → `opencode-go/muse-ember-1.1#high`.

Rules: one changing file = one owner at a time; agree on shared interfaces before parallel work. Terra/Astra do not write code (see `AGENTS.md`).

## Task Card (Terra provides before coding)

- **Goal/reference:** expected behavior (PAL SLES-52322 1.01 / test / log; version, initial state, input, comparison point).
- **Scope:** exact files; owner. Edit sources (`scripts/*`, `native/runner/overlay.cmake`, `native/runner/cmake/*`), not `build/native`.
- **Acceptance criterion:** command/steps + expected result.
- **Constraints:** CPU = logic/physics/sync; GPU = raster/textures/blending/graphics-data prep; no CPU fallback; do not block logic on readback/frame.
- **Verification/risks:** what to run; what not to touch.

## Workflow

1. **Intake/analysis (Terra):** check `git status`/branch, read `PROJECT_MAP.md`, locate change points in sources (not `build/native`). For an unclear cause, ask Astra one narrow question.
2. **Assignment:** task card; parallel only for non-overlapping files.
3. **Implementation (Luna-*):** minimal diff in sources, fix root cause (after grepping all callers).
4. **Verification/acceptance (Terra):** reproduce on isolated state, run checks, review diff, report: changed / passed / differs / not verified.

## Debugging (project-specific)

- Run: separate process, no sound by default, ISO read-only; memory card is a copy, one process per slot.
- Logic/timing: compare identical sim steps/input at different render rates or with graphics disabled; do not tie sim step to frame; do not skip interrupts/DMA/audio-sample boundaries.
- Graphics: trace packet → `SubmitImmediate`; verify GS memory sync/textures/depth/blend/HUD/video separately; `DRAKENGARD_PROFILE=1` (latch != FPS).
- If verification is unavailable: state why and give the exact command/condition; a successful build is not verification.
- Before publication: `scripts/check_public_tree.py` + manual diff; do not publish `run/`, `tests/` (data), `generated/`, `work/`, `tools/`, `build/`, `out/`, ISO/BIOS/saves/extracted data.
