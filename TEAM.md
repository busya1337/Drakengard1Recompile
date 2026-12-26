# Team

- **Terra** (this session, project lead): owns goals, architecture, integration, verification, and final decisions.
- **Astra** (`GPT-6.3 Astra`): consult on project direction, bottlenecks, task breakdown, and risky decisions before/ during major work.
- **Luna** (`GPT-6 Luna`, ChatGPT API subagent): writes code for assigned tasks.
- **Haiku** (subagent): writes code for small/parallel/routine tasks.

Rules:
- Terra does not hand off leadership; Terra reviews and integrates.
- Use Luna from ChatGPT API (not Opencode) for code-writing subagent work; use Haiku for small/parallel routine tasks.
- Give Luna/Haiku clear file ownership and acceptance criteria.
- Prefer parallel subagents when tasks do not overlap.
- Verify with tests/profiles/smoke before claiming completion.
