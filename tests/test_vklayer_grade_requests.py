#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan regional grade request coalescing and recovery without a GPU."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / ('grade-requests' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                  '-I', fp.SRC / 'vklayer', *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_grade_requests.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30)
