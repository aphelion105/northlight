#!/usr/bin/env python3
# northlight-test: requires=zig
"""Verify menu shelter generations with delayed and failed geometry builds."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / ('menu-geometry' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                  '-I', fp.SRC / 'vklayer', *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_menu_geometry.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30)
