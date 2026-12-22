#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig
"""Production WorldComposite bounds overlapping lamps on prelit indoor surfaces."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

parser = argparse.ArgumentParser()
parser.add_argument('--baseline-bin', type=Path, help='Also prove the previous WorldComposite clips the orange control.')
args = parser.parse_args()
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
backend = os.environ.get('NORTHLIGHT_TEST_D3D9', str(fp.system_d3d9()))
archive = []
if args.baseline_bin:
    from historical_headers import git_bytes
    # Compare clipping and no-lamp pixels within the original SDR contract.
    bounded = git_bytes('cat-file', 'blob', '44850348:shaders/compiled/WorldComposite.bin')
    assert hashlib.sha256(bounded).hexdigest() == 'c95b0c289cac4cdef206c40bb409b66acc5c002cd9196fb206bb012cfb3c1138'
    companion = out / 'bounded-original.bin'
    companion.write_bytes(bounded)
    archive = [str(args.baseline_bin.resolve()), str(companion)]
exe = out / 'local-brightness.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                '-Wno-return-type', *fp.include_flags(), str(fp.TESTS / 'local_brightness_gpu.cpp'),
                '-luser32', '-o', str(exe)], env=fp.zig_env(), check=True)
subprocess.run([str(exe), str(fp.COMPILED), backend, *archive],
               cwd=out, check=True, timeout=90)
