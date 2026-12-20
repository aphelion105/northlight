#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Run the same CPU kernels with each process-wide ISA ceiling."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

for arch in ('x86', 'x86_64'):
    exe = fp.output_dir() / ('cpu-simd-' + arch + '.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', arch + '-windows-gnu', '-std=c++17',
                    '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                    str(fp.TESTS / 'cpu_simd_equivalence.cpp'), '-o', str(exe)], env=fp.zig_env(), check=True)
    for cap in ('baseline', 'sse2', 'ssse3', 'sse4.1', 'avx', 'avx2', 'neon', 'unknown', 'auto'):
        subprocess.run([str(exe)], env={**os.environ, 'NORTHLIGHT_CPU_SIMD': cap}, check=True, timeout=30)

    scene = fp.output_dir() / ('cpu-simd-scene-' + arch + '.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', arch + '-windows-gnu', '-std=c++17',
                    '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                    str(fp.TESTS / 'cpu_simd_scene.cpp'), '-o', str(scene)], env=fp.zig_env(), check=True)
    with tempfile.TemporaryDirectory() as work:
        volume = Path(work) / 'fog.raw'
        reference = None
        for cap in ('baseline', 'ssse3', 'avx', 'auto'):
            args = [str(scene), str(volume)]
            if '--timings' in sys.argv:
                args.append('--timings')
            subprocess.run(args, env={**os.environ, 'NORTHLIGHT_CPU_SIMD': cap}, check=True, timeout=60)
            data = volume.read_bytes()
            if reference is None:
                reference = data
            if not data or data != reference:
                raise RuntimeError(f'{arch}/{cap} fog volume differs from baseline')

if '--timings' in sys.argv:
    exe = fp.output_dir() / 'cpu-simd-timing.exe'
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                    '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                    str(fp.TESTS / 'cpu_simd_timing.cpp'), '-o', str(exe)], env=fp.zig_env(), check=True)
    for cap in ('baseline', 'auto', 'ssse3', 'avx', 'auto', 'baseline'):
        subprocess.run([str(exe)], env={**os.environ, 'NORTHLIGHT_CPU_SIMD': cap}, check=True, timeout=60)
