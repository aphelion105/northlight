## Test Execution (`run_tests.py`)

Suites for `python scripts/run_tests.py`:

- `--suite source`: source/tooling changes
- `--suite architecture`: frame demand / capture ownership
- `--suite gpu`: affected device/image contracts
- `--list`: inspect test names/tags rather than grepping all of `tests/`
- `--strict`: everything must PASS for success
- `--agent`: compact output for AI agents (non-passing tests with log paths + summary only)

- Always pass `--agent` when running tests (e.g. `python scripts/run_tests.py --agent test_name.py`). Never dump full passing test output into context.

- Run targeted tests or suites first. Pass a test pattern or named suite from `tests/suites.json` instead of running all of `tests/test_*.py`:
  `python scripts/run_tests.py --agent test_<pattern>*`. Run the full suite once, at the end.

- For a Vulkan layer GPU case, use the [file guide](../../tests/README.md#adding-a-vulkan-layer-gpu-case)
  to choose the existing script by the behaviour under test. Set up its scene locally and run that script alone first.

- After adding a new test script, run `python scripts/run_tests.py --agent --update-discovery` (updates
the inventory, runs nothing) and add the test to the named suite whose contract it
protects. Test artifacts belong in `fp.output_dir()`.

- Acceptance reports must match the current source tree: skipped coverage and STALE
reports do not establish success. Component checks do not prove game FPS.

- Save verbose logs to disk. `--agent` prints each failing test's log path; read only that log or the failing test's directory under `out/test-output/<unique-run>/<test>/` (never scan all of `out/test-output/`).

- Respect suite flags & known failures. Use `--require client` when testing client-dependent renderer paths so missing binaries fail loudly instead of silently `SKIP`ping. Do not remove `known-fail=...` tags from `tests/KNOWN_FAILURES.md` unless a test reports `XPASS`.

- Run new or previously failing GPU tests one per invocation: a bad one can take down the display and force a reboot.