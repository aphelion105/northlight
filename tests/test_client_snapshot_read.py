#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Test the x86 SEH capture, the mapped D3D9 copy and the mapped upload copy against inaccessible pages."""
from pathlib import Path
import os
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(root), str(root / 'scripts')]
import northlight_paths as fp
import build_renderer

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
obj = out / 'client_snapshot_copy.obj'
exe = out / 'snapshot-read.exe'
env = fp.zig_env()
build_renderer.build_client_copy(fp.zig(), env, obj)
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                '-O2', '-UNDEBUG', '-I', str(fp.SRC / 'core'), '-I', str(fp.SRC / 'proxy'),
                str(fp.TESTS / 'client_snapshot_read_windows.cpp'), str(obj),
                '-o', str(exe)], env=env, check=True)
subprocess.run([str(exe)], check=True, timeout=60)
for target in ('x86-windows-gnu', 'x86_64-windows-gnu'):
    exe = out / f'mapped-read-{target}.exe'
    subprocess.run([str(fp.zig()), 'c++', '-target', target, '-std=c++17', '-O2', '-UNDEBUG', '-Wall', '-Werror',
                    '-I', str(fp.SRC / 'core'), str(fp.TESTS / 'mapped_read_windows.cpp'), '-o', str(exe)], env=env, check=True)
    for cpu in ('auto', 'baseline'):
        subprocess.run([str(exe)], env=dict(os.environ, NORTHLIGHT_CPU_SIMD=cpu), check=True, timeout=60)
