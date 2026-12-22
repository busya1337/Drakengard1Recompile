---
name: graphify
description: "Use for questions about this project's architecture, file relationships, and code structure. Query an existing Graphify graph when available and verify findings against source."
---

# Graphify

Use the locally installed Graphify CLI to explore the project knowledge graph. Graph outputs are generated locally in `graphify-out/` and are excluded from Git.

## Existing graph

1. Check whether `graphify-out/graph.json` exists and whether it corresponds to the current source revision. A graph may be stale after source changes.
2. If available, use `graphify query "<question>"` for broad questions. Use `graphify path "<from>" "<to>"` for connections or `graphify explain "<name>"` for a node.
3. For precise lookups, check `graphify --help` for supported commands such as `def`, `callers`, `callees`, `importers`, `tests`, and `outline`. Command availability depends on the installed version.
4. Verify important claims against the source locations returned by the graph. Clearly distinguish inferred connections from observed ones.

## Missing or stale graph

For a targeted lookup, search the source directly. If a graph is useful for repeated structural questions, use the installed CLI's documented build command on the intended source directory. Check `graphify --help` before using update or export options. Avoid scanning private game data, generated files, build outputs, and local saves. Do not publish graph outputs.

If the CLI is unavailable, state that limitation and use source search. Do not install software or upload project data without authorization.
