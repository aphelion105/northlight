#!/usr/bin/env python3
# northlight-test: requires=zig
"""Verify camera rows, effect calibration and host-specific register ownership."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / ('effect-registers' + ('.exe' if sys.platform == 'win32' else ''))
subprocess.run([str(fp.zig()), 'c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                *fp.test_include_flags(), str(fp.TESTS / 'effect_registers.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
