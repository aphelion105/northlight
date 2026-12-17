# Testing rules

Suites for `python scripts/run_tests.py`:

- `--suite source`: source/tooling changes
- `--suite architecture`: frame demand / capture ownership
- `--suite gpu`: affected device/image contracts
- `--list`: inspect a selection without starting tools
- `--strict`: everything must PASS for success

`python scripts/run_tests.py test_name.py`: run single test by name

Also run affected tests beyond these suites.

After adding a test, run `python scripts/run_tests.py --update-discovery` (updates
the inventory, runs nothing) and add the test to the named suite whose contract it
protects. Test artifacts belong in `fp.output_dir()`.

Acceptance reports must match the current source tree: skipped coverage and STALE
reports do not establish success. Component checks do not prove game FPS.
