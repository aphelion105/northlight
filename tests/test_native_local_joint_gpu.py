#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client,stormlib shared-build=native_local_comparison.py
"""Compile current combined native source; guard actual dependencies through GPU parity."""
from pathlib import Path
import argparse,json,os,subprocess,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from native_local_comparison import comparison_receipt, sha
ap=argparse.ArgumentParser();ap.add_argument('--output',type=Path);ap.add_argument('--baseline-receipt',type=Path);ap.add_argument('--allow-game-process',action='store_true',default=os.environ.get('NORTHLIGHT_TEST_ALLOW_RUNNING_GAME')=='1');ap.add_argument('--sampler-bulk-mode',type=int,choices=range(6));args=ap.parse_args()
if args.output is None:
    args.output = fp.output_dir() / 'run'
out=args.output.resolve();out.mkdir(parents=True,exist_ok=True)
shared = os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD') and args.baseline_receipt is None
if args.baseline_receipt is None:
    args.baseline_receipt = comparison_receipt(out / 'control', control=True)
    if args.sampler_bulk_mode is None:
        # Enable the sampler verifier. It iterates over all six modes and
        # restores this selected mode for the image comparison.
        args.sampler_bulk_mode = 1
receipt = comparison_receipt(out)
guard = json.loads(receipt.read_text())['source_sha256']
cmd=[sys.executable,str(fp.TESTS/'test_native_local_vertex_reuse_gpu.py'),'--output',str(out/'gpu')]
if not shared:
    cmd += ['--candidate-receipt',str(receipt),'--baseline-receipt',str(args.baseline_receipt.resolve())]
if args.allow_game_process:cmd.append('--allow-game-process')
if args.sampler_bulk_mode is not None:cmd+=['--sampler-bulk-mode',str(args.sampler_bulk_mode)]
subprocess.run(cmd,check=True)
assert all(sha(p)==digest for p,digest in guard.items()),'Actual source dependency changed during GPU verification'
(out/'validation.json').write_text(json.dumps({'pass':True,'source_sha256':guard,'actual_dependency_count':len(guard),'candidate_receipt_sha256':sha(receipt),'gpu_receipt_sha256':sha(out/'gpu/validation.json'),'baseline_receipt_sha256':sha(args.baseline_receipt),'timing_claim':False},indent=2)+'\n');print('NATIVE_JOINT_REGRESSION_PASS',len(guard),flush=True)
