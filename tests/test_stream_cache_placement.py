#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise Windows stream scheduling and ownership in a disposable process."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
for arch in ('x86', 'x86_64'):
    exe = out / f'stream-cache-placement-{arch}.exe'
    subprocess.run([str(fp.zig()), 'c++', '-target', arch + '-windows-gnu', '-std=c++17',
                    '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                    str(fp.TESTS / 'stream_cache_placement_windows.cpp'), '-o', str(exe)],
                   env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
