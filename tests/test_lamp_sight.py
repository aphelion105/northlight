#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Lamps that light no visible surface must not use up LocalLightLimit slots."""
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out = fp.output_dir() / 'lamp-sight'
out.mkdir(parents=True, exist_ok=True)
exe = out / 'lamp-sight.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-O2', '-UNDEBUG', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-DNORTHLIGHT_OVERLAY_VULKAN=1', '-I', str(fp.SRC / 'vklayer'), *fp.test_include_flags(),
                str(fp.TESTS / 'test_lamp_sight.cpp'), str(fp.src('world_gi.cpp')),
                '-o', str(exe)], env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=60)
