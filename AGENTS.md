Northlight is a graphics addon for World of Warcraft 3.3.5a (WotLK).

## Required language

Use English for all Northlight interface text (menus, settings, buttons,
tooltips, status messages, errors) across the game integration, overlay,
installer and command-line tools, whatever language chat or the host uses.
Use English for all project artifacts too: docs, release notes, reports, logs,
test output, and authored text in screenshots, charts and videos. Capture UI
evidence with the interface set to English. Check the language of changed
interfaces and artifacts before handoff.

## Code Exploration & Reading Strategy
- **Graph first:** Always call `codegraph_explore` first (or `rtk codegraph explore "QUERY"` / `codegraph explore "QUERY"` via `Bash` if MCP tools are unavailable) for any structural question, symbol lookup, call flow, or blast-radius check.
- **Delegation:** Keep routine exploration, quick searches and trivial edits local.
  Delegate parallelizable multi-file investigations when CodeGraph or targeted
  searches leave **more than 6 files or more than 1,500 lines** to inspect.
  Also delegate independent regression reviews, large log analysis and visual
  comparisons. Use the narrowest matching read-only role, avoid duplicate reads
  and request concise findings with `file:line` references and uncertainties.
- **Targeted line reads:** For smaller inspections, locate exact symbols/lines first, then use `Read` with explicit `offset` and `limit` (**max 260 lines** per call, staying under `context-mode`'s 16KB cap). For analyzing or filtering large files (>15KB), use `ctx_execute` instead of chunked `Read` loops.
- **Trust graph output:** Treat returned CodeGraph snippets as already read; do not re-verify with `grep` or `Read` unless a staleness warning (`⚠`) appears.

## Windows builds

On Windows, run Zig compilation, renderer builds, native/GPU test runners and
package verification outside the agent's restricted sandbox, through the normal
approval mechanism (Codex: `exec_command` with `sandbox_permissions:
"require_escalated"`).

## Repository rules that are easy to break

- Every file basename must be unique across the repository: includes use bare
  names. `scripts/check_layout.py` enforces this.
- Preserve each file's line endings (repo has both LF and CRLF; `.gitattributes`
  has `* -text` because hash gates compare raw bytes; new files match siblings
  or use LF). After bulk edits or delegated passes, compare `git diff HEAD --stat`
  against `--ignore-space-at-eol`, match any flipped file to `git cat-file blob
  HEAD:<file>` (not `git show`), and instruct delegated agents to preserve EOLs.
- `.gitignore` starts with `/*`, so a new top-level folder is ignored until it
  is allowed explicitly. Prefer the existing folders.
- Existing root Python entry points and installer paths are public
  compatibility contracts.
- For routine checks, use `python scripts/run_tests.py --agent --discard-passed`
  with the default output directory. Reserve `--output` and `--record` for runs
  that need to persist. Omit `--discard-passed` when inspecting passing fixtures.
- Enable the pre-commit hook once per clone with
  `git config core.hooksPath githooks`. It rejects files over 5 MB and game or
  binary payloads.

## Backend boundaries

Keep the backends apart. Shared code belongs in backend-neutral helpers such as
`src/world/world_context_x64_image.h`, not in one backend the others include.
Guard x64-only changes so the x86 build is unchanged.

## Plans

Save working plans to `.agents/plans/` (gitignored). Shared plans go in
`docs/plans/`.

## Docs

- [Architecture](docs/architecture.md): read when changing runtime ownership or pass dependencies.
- [Development](docs/development.md): read for the repository map and build and test commands. Check the [renderer integration paths](docs/development.md#renderer-integration-paths) before editing shared code and the [C++ conventions](docs/development.md#c-conventions) before editing C++.
- [x64 Vulkan layer](docs/x64-vulkan-layer.md): read when working on `src/vklayer/`.
- [Vulkan layer rules](.agents/docs/vulkan-layer-rules.md): read before adding, editing, or reviewing hooks, passes, resources, or SPIR-V rewriters in `src/vklayer/`.
- [x64 client identity](.agents/docs/x64-client-identity.md): read when an x64 effect is missing, or before any reverse engineering of `WowClient64.exe`.
- [Testing rules](.agents/docs/testing-rules.md): read when running 1 or more tests, adding a test or judging acceptance reports.
- [Live client testing](.agents/docs/live-client-testing.md): read before running the game client or measuring performance.
- [Agent setup](.agents/docs/agent-setup.md): read when adding a doc, skill or rule, or wiring a new agent. Read the [capture guidance](.agents/docs/agent-setup.md#screenshots-and-runtime-logs) before inspecting screenshots or runtime logs.
