#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Test the x86 SEH capture and mapped D3D9 copy against inaccessible pages."""
from pathlib import Path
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
