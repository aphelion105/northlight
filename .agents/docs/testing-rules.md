## Test Execution (`run_tests.py`)

Suites for `python scripts/run_tests.py`:

- `--suite source`: source/tooling changes
- `--suite architecture`: frame demand / capture ownership
- `--suite gpu`: affected device/image contracts
- `--list`: inspect test names/tags rather than grepping all of `tests/`
- `--strict`: everything must PASS for success

- `python scripts/run_tests.py test_name.py`: run single test by name

- Run targeted tests or suites first. Pass a test pattern or named suite from `tests/suites.json` instead of running all of `tests/test_*.py`:
  `python scripts/run_tests.py test_<pattern>*`. Run the full suite once, at the end.

- After adding a test, run `python scripts/run_tests.py --update-discovery` (updates
the inventory, runs nothing) and add the test to the named suite whose contract it
protects. Test artifacts belong in `fp.output_dir()`.

- Acceptance reports must match the current source tree: skipped coverage and STALE
reports do not establish success. Component checks do not prove game FPS.

- Filter stdout to failures & summary: Pipe runner output so passing/skip lines don't flood context:
  `python scripts/run_tests.py <pattern> 2>&1 | Select-String -Pattern "FAIL|XPASS|ERROR|Traceback|Assertion|summary|passed|failed" -Context 2,4 | Select-Object -First 60`

- Never dump full passing test output into context.

- Save verbose logs to disk. If a failure needs deeper inspection, redirect output to a temp file and read only the failing section instead of re-running repeatedly.

- Read per-test reports on failure. Detailed logs are written to `out/test-output/<unique-run>/<test>/`. Inspect only the failing test's directory (and never scan all of `out/test-output/`).

- Respect suite flags & known failures. Use `--require client` when testing client-dependent renderer paths so missing binaries fail loudly instead of silently `SKIP`ping. Do not remove `known-fail=...` tags from `tests/KNOWN_FAILURES.md` unless a test reports `XPASS`.

- Run new or previously failing GPU tests one per invocation: a bad one can take down the display and force a reboot.