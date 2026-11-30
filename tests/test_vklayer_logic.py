#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan layer helpers (src/vklayer/vklayer_logic.h): projection decode, fallback, ao.ini, push constants."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / ('vklayer-logic' + ('.exe' if sys.platform == 'win32' else ''))
subprocess.run([str(fp.zig()), 'c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                '-I', str(fp.SRC / 'vklayer'), str(fp.TESTS / 'vklayer_logic.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
