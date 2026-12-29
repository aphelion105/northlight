#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client,stormlib shared-build=native_local_comparison.py
"""Compare frozen native vertex-reuse executables with a validated prior build."""
from pathlib import Path
import argparse, json, os, sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from fixture_inputs import native_programs
from native_local_comparison import backends, cases, check_game, comparison_receipt, executables, render, sha

ap=argparse.ArgumentParser();ap.add_argument('--candidate-receipt',type=Path);ap.add_argument('--baseline-receipt',type=Path);ap.add_argument('--output',type=Path);ap.add_argument('--allow-game-process',action='store_true',default=os.environ.get('NORTHLIGHT_TEST_ALLOW_RUNNING_GAME')=='1');ap.add_argument('--sampler-bulk-mode',type=int,choices=range(6));args=ap.parse_args()
if args.output is None:
    args.output = fp.output_dir() / 'run'
check_game(args.allow_game_process)
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
# Explicit receipt pairs describe an independent comparison, even under a runner.
shared = os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD') if not (args.candidate_receipt or args.baseline_receipt) else None
if args.candidate_receipt is None:
    args.candidate_receipt = comparison_receipt(out / 'current')
if args.baseline_receipt is None:
    args.baseline_receipt = comparison_receipt(out / 'control', control=True)
inputs = {str(p): sha(p) for p in (args.candidate_receipt, args.baseline_receipt)}
candidate = executables(args.candidate_receipt)
baseline = executables(args.baseline_receipt)
for kind in candidate:
    assert sha(candidate[kind]) != sha(baseline[kind]), f'Identical {kind} controls'

devices = backends()
if shared:
    control_root = Path(shared)
    programs = control_root / 'programs'
    controls = json.loads((control_root / 'controls.json').read_text())
    for path in (args.baseline_receipt, *devices.values()):
        assert str(path) in controls['inputs'], f'Unexpected control input: {path}'
    for path, digest in controls['inputs'].items():
        assert sha(path) == digest, f'Shared control input changed: {path}'
    inputs.update(controls['inputs'])
else:
    control_root = out
    programs = native_programs(out / 'programs')

results = []
fgrPairs = 0
for case in cases(devices):
    results.append(render(out, case, 'candidate', candidate, devices, programs, args.sampler_bulk_mode))
    if shared:
        control = controls['results'][str(case)]
    else:
        control = render(out, case, 'baseline', baseline, devices, programs)
    results.append(control)
    current = out / case / 'candidate'
    reference = control_root / case / 'baseline'
    assert sha(reference / 'readbacks.txt') == control['digest_sha256'], f'Control changed: {case}'
    assert (current / 'readbacks.txt').read_bytes() == (reference / 'readbacks.txt').read_bytes(), f'Image mismatch: {case}'
    assert {p.name for p in current.glob('*.fgr')} == {p.name for p in reference.glob('*.fgr')}, case
    for path in current.glob('*.fgr'):
        assert path.read_bytes() == (reference / path.name).read_bytes()
        fgrPairs += 1
assert executables(args.candidate_receipt) == candidate
assert executables(args.baseline_receipt) == baseline
assert all(sha(p) == digest for p, digest in inputs.items()), 'Comparison inputs changed during GPU verification'
(out/'validation.json').write_text(json.dumps({'pass':True,'candidate_receipt_sha256':sha(args.candidate_receipt),'baseline_receipt_sha256':sha(args.baseline_receipt),'candidate_receipt':str(args.candidate_receipt.resolve()),'baseline_receipt':str(args.baseline_receipt.resolve()),'runner_sha256':sha(__file__),'backends_sha256':{str(p):sha(p) for p in devices.values()},'results':results,'raw_fgr_pairs':fgrPairs,'full_readbacks_bitexact':True,'frozen_executables_not_future_source_head':True,'game_launched':False,'timing_claim':False},indent=2)+'\n');print('NATIVE_VERTEX_REUSE_MATRIX_PASS',len(results),fgrPairs,flush=True)
