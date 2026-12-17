Northlight is a graphics addon for World of Warcraft 3.3.5a (WotLK).

## Required language

Use English for all Northlight interface text (menus, settings, buttons,
tooltips, status messages, errors) across the game integration, overlay,
installer and command-line tools, whatever language chat or the host uses.
Use English for all project artifacts too: docs, release notes, reports, logs,
test output, and authored text in screenshots, charts and videos. Capture UI
evidence with the interface set to English. Check the language of changed
interfaces and artifacts before handoff.

## CodeGraph

Codegraph needs installing by a human before use. If this repository has a
`.codegraph/` index, use `codegraph_explore` or `codegraph explore` before
searching or reading code. Do not create an index.

## Windows builds

On Windows, run Zig compilation, renderer builds, native/GPU test runners and
package verification outside the agent's restricted sandbox, through the normal
approval mechanism (Codex: `exec_command` with `sandbox_permissions:
"require_escalated"`). Inside the sandbox Zig 0.15.2 fails with
`error: Unexpected`, even for `int main(){return 0;}`.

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
- Enable the pre-commit hook once per clone with
  `git config core.hooksPath githooks`. It rejects files over 5 MB and game or
  binary payloads.

## Backends and building

Know which integration path a change targets before editing shared code:

- x86 D3D9 proxy (`python scripts/build_renderer.py`) for 3.3.5a `Wow.exe`.
- x64 D3D9 proxy (`python scripts/build_renderer.py --x64`, output in
  `out/x64-proxy/`) for `WowClient64.exe -d3d`, on system D3D9 or DXVK.
- Vulkan layer (`src/vklayer/`): `python scripts/package_vulkan_layer.py`.
- Source-linked x64 client (`scripts/integrations/wowdecomp/`).

Keep the backends apart. Shared code belongs in backend-neutral helpers such as
`src/world/world_context_x64_image.h`, not in one backend the others include.
Guard x64-only changes so the x86 build is unchanged.

## Testing

`python scripts/run_tests.py --suite source --strict` for source/tooling changes.

## Plans

Save working plans to `.agents/plans/` (gitignored). Shared plans go in
`docs/plans/`.

## Docs

- [Architecture](docs/architecture.md): read when changing runtime ownership or pass dependencies.
- [Development](docs/development.md): read for the repository map, build and test commands.
- [x64 Vulkan layer](docs/x64-vulkan-layer.md): read when working on `src/vklayer/`.
- [Vulkan layer rules](.agents/docs/vulkan-layer-rules.md): read before adding or editing hooks, passes, resources, or SPIR-V rewriters in `src/vklayer/`.
- [x64 client identity](.agents/docs/x64-client-identity.md): read when an x64 effect is missing, or before any reverse engineering of `WowClient64.exe`.
- [Testing rules](.agents/docs/testing-rules.md): read when choosing a test suite, adding a test or judging acceptance reports.
- [Live client testing](.agents/docs/live-client-testing.md): read before running the game client or measuring performance.
- [Agent setup](.agents/docs/agent-setup.md): read when adding a doc, skill or rule, or wiring a new agent.
