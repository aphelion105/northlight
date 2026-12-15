Northlight is a graphics addon for World of Warcraft 3.3.5a (WotLK).

## Required language

Use English for all Northlight interface text, including menus, settings,
buttons, tooltips, status messages, and errors. Apply this rule across the
game integration, overlay, installer, and command-line tools regardless of
the language used in chat or on the host system.

Use English for all project artifacts. This includes documentation, release
notes, reports, logs, test output, and all authored text in screenshots,
charts, videos, and other generated outputs. Capture UI evidence with the
interface set to English. Check the language of changed interfaces and
artifacts before handing them off.

## CodeGraph

Codegraph needs to be installed by the human before it can be used.
If this repository has a `.codegraph/` index, use `codegraph_explore` or
`codegraph explore` before searching or reading code. Do not create an index.

## Windows builds

On Windows, run Zig compilation, renderer builds, native/GPU test runners and
package verification outside the agent's restricted sandbox, through the normal
approval mechanism (in Codex: `exec_command` with `sandbox_permissions:
"require_escalated"`). The restricted execution sandbox makes Zig 0.15.2 fail with
`error: Unexpected`, even for `int main(){return 0;}` and fresh repository-local
caches. The identical compiler command succeeds outside that sandbox.

Use `python scripts/build_renderer.py` for the production DLL. It checks the
compiler before the expensive renderer build. Keep the existing Zig version,
shader freshness gates and release-package verification.

## Structure and validation

Read `docs/architecture.md` for runtime ownership and `docs/development.md` for
the repository map and commands. New development tools belong in `scripts/`,
tests in `tests/`, and current documentation in `docs/`. Existing root Python
entry points and installer paths are public compatibility contracts.

Use `python scripts/run_tests.py --suite source --strict` for source/tooling
changes. For frame demand or capture ownership, also run the `architecture`
suite; use `gpu` for the affected device/image contracts. `--list` inspects a
selection without starting tools. Run affected tests beyond these focused suites.

After adding a test, run `python scripts/run_tests.py --update-discovery` (it
updates the inventory without executing tests). Add it to the relevant named
suite when it protects that contract. Artifacts belong in `fp.output_dir()`.
Acceptance reports must match the current source tree: skipped coverage and
STALE reports do not establish success. Component checks do not prove game FPS.

## Repository rules that are easy to break

- Every file basename must be unique across the repository: includes use bare
  names. `scripts/check_layout.py` enforces this.
- Keep LF line endings. `.gitattributes` has `* -text` because hash gates
  compare raw bytes.
- `.gitignore` starts with `/*`, so a new top-level folder is ignored until it
  is allowed explicitly. Prefer the existing folders.
- Enable the pre-commit hook once per clone with
  `git config core.hooksPath githooks`. It rejects files over 5 MB and game or
  binary payloads.

## Backends

Northlight has several separate integration paths. Know which one a change
targets before editing shared code:

- x86 D3D9 proxy (`python scripts/build_renderer.py`) for the 3.3.5a `Wow.exe`.
- x64 D3D9 proxy (`build_renderer.py --x64`, output in `out/x64-proxy/`) for
  `WowClient64.exe -d3d`, on system D3D9 or DXVK.
- Vulkan layer (`src/vklayer/`) for an unmodified `WowClient64.exe -vulkan`.
  Read `docs/x64-vulkan-layer.md` first.
- Source-linked x64 client (`scripts/integrations/wowdecomp/`).

Keep the backends apart. Code they share belongs in backend-neutral helpers
such as `src/world/world_context_x64_image.h`, not in one backend that the
others then include. Guard x64-only changes so the x86 build is unchanged.

## x64 client identity

x64 world reads locate client data by code signatures in
`src/world/world_context_x64_layout.h`. A different `WowClient64.exe` build
can make them fail quietly: world GI, AO and Tideglass inputs switch off while
the renderer keeps running. Before debugging a missing x64 effect, check
`northlight-renderer.log` for `WORLD context rejected` (with `map=""`) or
`CITY context rejected camera=Client`, and note the exe's PE timestamp.

Before any reverse engineering of the client (disassembly, signature hunting,
offset or layout work), check for a PDB beside `WowClient64.exe`
(`WowClient64.pdb` or any `*.pdb` in the client directory). Its symbols and
types replace guesswork; use them when present.
Read the pdb findings investigation: `docs/investigations/wowclient64-pdb-20261215.md`

## Live client testing

- The client overwrites `northlight-renderer.log` on each launch. Copy it
  after every run you want to compare.
- Each relaunch needs a manual login. Batch changes before rebuilding.
- Never scan the client's mapped GPU memory from the CPU unless absolutely necessary. It is device-local
  and a scan can stall the client for many seconds.

## Performance measurement

- A/B runs need a matched view: park the character, do not move the camera,
  and alternate baseline and candidate runs with the same settings (including
  `RenderProfile`).
- Do not judge by the client's Lua FPS. It has a floor near 8 ms. Report the renderer's frame interval, GPU GameScene time or
  replay time per draw.
- A single A/B pair that differs by less than about 1 ms is noise. Repeat it.

## Tests
- After adding a test in /tests, run `--update-discovery` to add it to test suite

## Documentation layout

- `docs/` root: current reference documents (architecture, development,
  feature guides).
- `docs/investigations/<topic>-YYYYMMDD.md`: measurements and findings.
- `docs/plans/`: active plans. Plans that were tried and failed go in
  `docs/plans failed/`.
- `docs/release notes/` and `docs/changelog.md`: user-facing changes.
