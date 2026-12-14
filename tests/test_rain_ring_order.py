#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Compare Tideglass rain ring selection to the original x86 float ordering."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
exe = out / 'rain-ring-order.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', '-I',
                str(fp.REPO / 'tideglass' / 'src' / 'client'),
                str(fp.TESTS / 'rain_ring_order_windows.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=60)
