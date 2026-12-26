# Team

- **Sol** (primary Codex agent and project lead) owns goals, architecture, task assignment, integration, verification, and final decisions.
- **Astra** (`gpt-6.3-astra`) advises Sol on project direction, bottlenecks, task breakdown, and risky decisions before and during major work.
- **Luna** (`gpt-6-luna`) implements code changes and review fixes assigned by Sol.

## Workflow

- Sol runs Astra and Luna as Codex subagents with the model IDs above. Sol retains leadership and reviews and integrates Luna's work.
- Sol gives Astra a focused question and passes relevant findings to Luna with the task.
- Sol gives Luna explicit file ownership and acceptance criteria. Use separate Luna instances for independent code tasks with non-overlapping file ownership.
- Sol verifies the integrated result with the applicable tests, profiles, or smoke checks. See `AGENTS.md` for verification requirements.
