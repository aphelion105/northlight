## Running Tests (`scripts/run_tests.py`)

Routine: `python scripts/run_tests.py --agent --discard-passed <pattern|--suite NAME>`

### Selection & Suites
- Target changes first: `python scripts/affected_tests.py --run`, a pattern (`test_<pat>*`), or `--suite NAME`. Run the full suite once at the end if needed.
- `validate_*.py` and `verify_*.py` run only when named explicitly.
- Suites (see `tests/suites.json` for descriptions):
  - No-GPU: `source`, `architecture`, `cpu-bounds`, `cpu-materials`, `hdr-smoke`, `packaging`, `x64-clients`
  - GPU: `gpu_d3d9`, `gpu_d3d11`, `gpu_vulkan`, `vklayer`
  - Subsystem / broad: `automated-regressions`, `material-cache`, `stream-buffers`, `lighting-composite`
  - Release / experiments: `release-live`, `shadow-experiments`, `weather-experiments`, `gpu-bvh-prototype`

### Key Flags
- `--agent`: always pass; prints only non-passing tests (with log paths) + summary. Add `--heartbeat` on long runs for 1/min stderr progress.
- `--discard-passed`: removes passing fixture dirs (keeps logs/reports) and enables result cache (`CACHED`) unless paired with `--output`, `--record`, `--strict`, or `--no-result-cache`. Omit to inspect passing fixtures.
- `--list`: print matching tests/tags without probing tools or running (use instead of grepping `tests/`).
- `--strict`: fail on any non-`PASS` (`SKIP`/`XFAIL`/`XPASS`); forces cold fixture builds and disables result cache. Use for acceptance, not fast iteration.
- `--require <reqs>`: comma-separated requirements that `FAIL` instead of `SKIP` (use `--require client` for client-dependent paths).
- `--include-experiments`: include `experiment` tests in default run.
- `-j N`: parallel jobs (default `max(4, cpus/2)`; `-j 1` serial; `timing` tests always run alone last).
- `--output <new-dir>` / `--record <VER>`: keep artifacts indefinitely (`--record` forbids `--discard-passed` and `--output`).
- `--cleanup`: standalone maintenance command (exits without running tests) that deletes transient per-run fixture/scratch dirs, incomplete automatic runs, orphaned `fixture-cache` scratch dirs, and direct `out/` test-artifact folders while preserving `results.json`, `results.tsv`, `logs/`, `--record` archives, and reusable caches.

### Execution & Failures
- Do not edit files during a run: inputs are hashed before and after; drift marks the run `STALE` (exit 1) and skips caching.
- `INCOMPLETE` (`SKIP`/`XFAIL`/`XPASS`) exits `0` without `--strict`. `STALE` or skipped reports do not prove acceptance (`--verify-report <results.json>` checks a `PASS` report against the current tree); component checks do not prove game FPS.
- On failure, read only the log path printed by `--agent` or `out/test-output/<run>/<test>/`; never scan all of `out/test-output/`.
- Run new or previously failing GPU tests one per invocation: a bad one can crash the display and force a reboot.
- Do not remove `known-fail=<reason>` tags (or `tests/KNOWN_FAILURES.md` entries) unless the test reports `XPASS`.

### Adding Tests
- Tag in the first 30 lines: `# northlight-test: requires=a,b <flags> [known-fail=<reason>]` (`known-fail=` last; flags: `timing`, `prebuild`, `slow`, `manual`, `experiment`, `mutex=<name>`, `shared-build=<script>`).
- Write artifacts to `fp.output_dir()`.
- After adding or removing a test, run `python scripts/run_tests.py --agent --update-discovery` (updates `tests/discovery.txt`, runs nothing) and add it to its suite in `tests/suites.json`.
- For a Vulkan layer GPU case, pick the existing script via [file guide](../../tests/README.md#adding-a-vulkan-layer-gpu-case), set up its scene locally, and run it alone first.
