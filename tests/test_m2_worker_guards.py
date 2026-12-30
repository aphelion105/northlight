#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Check x86 M2 scene admission and palette reuse with synthetic records."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
for mode in ('-O0', '-O2'):
    exe = out / ('m2-worker-guards' + mode + '.exe')
    fp.build_fixture([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                      mode, '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                      str(fp.TESTS / 'm2_worker_guards.cpp'), '-o', str(exe)])
    subprocess.run([str(exe)], check=True, timeout=30)
