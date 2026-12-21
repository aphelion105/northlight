# Agent setup

How coding agents are wired into Northlight. Read when adding a doc, skill or rule.

## Layout

- `AGENTS.md`: lean, agent-neutral index loaded every session. Only universal
  commands and hard constraints; everything else is a linked doc with a
  "read when…" hook.
- `.agents/docs/`: agent-facing docs extracted from `AGENTS.md` (tracked).
- `.agents/plans/`: agents' working plans (gitignored, private).
- `docs/`: project documentation for humans and agents (see below).

The `.gitignore` is an allowlist (`/*`): `.claude/`, `.gemini/`, `GEMINI.md` and
other agent files stay local unless explicitly allowed.

## Project docs layout

- `docs/`: current reference (architecture, development, feature guides)
- `docs/investigations/<topic>-YYYYMMDD.md`: measurements and findings
- `docs/plans/`: active shared plans; `docs/plans failed/`: tried and failed plans
- `docs/release notes/`, `docs/changelog.md`: user-facing changes

Every file basename must stay unique across the repository.

## Hooking up an agent

- **Codex** and other agents that read `AGENTS.md` natively: nothing to do.
- **Claude Code** (v2.1.277+) reads `AGENTS.md` itself. Any `CLAUDE.md`,
  `.claude/CLAUDE.md` or `CLAUDE.local.md` in the repo or a parent directory makes
  it read that file *instead*, even an empty one. Delete it, or make its first
  line `@AGENTS.md`, or set **Project instructions** to `claude-md-and-agents-md`.
- **Gemini CLI**: put `@AGENTS.md` in a local `GEMINI.md` (Gemini's import syntax),
  or set `"context": {"fileName": ["AGENTS.md"]}` in `.gemini/settings.json`.
- **Any other agent**: point its entry-file mechanism at `AGENTS.md`.

Shared skills, if any are added, live in `.agents/skills/<name>/` with relative
symlinks from each agent's skills dir (e.g. `.claude/skills/<name>`); on Windows
symlinks need Developer Mode and `git config core.symlinks true`.

## Screenshots and runtime logs

- Before using `tools.view_image`, downscale or crop one screenshot with Python Pillow (`PIL`) to a temporary JPEG at quality 80 and at most 1024 pixels wide. View that single reduced image. Keep full-resolution screenshots and multi-image loops out of `view_image`.
- Query `northlight.vulkan.log` and other runtime logs on disk with line caps. Keep runtime logs out of prompt attachments.

## Checking a new doc's hook

After extracting a doc, give a fresh session a task that needs it and check it
opens the doc. A miss means the "read when…" hook in `AGENTS.md` is too weak.
