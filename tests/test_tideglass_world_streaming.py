#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise bounded Tideglass imports with a deterministic texture cache and no game files."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

src = fp.REPO / 'tideglass/src'
exe = fp.output_dir() / 'tideglass-world-streaming.exe'
sources = [src / 'world' / f'world_{name}.cpp' for name in ('adt', 'model', 'wmo', 'horizon', 'texture', 'texture_cache')]
command = [fp.zig(), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
           '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-DWATER_TEXTURE_RECIPE="' + 'a' * 64 + '"',
           '-I', src, fp.TESTS / 'test_tideglass_world_streaming.cpp', *sources, '-ladvapi32', '-o', exe]
subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=30)
