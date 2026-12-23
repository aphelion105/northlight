#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Vulkan layer water.ini snapshots and capture demand (src/vklayer/water_frame_settings.h)."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / 'vklayer-water-settings.exe'
tideglass = fp.REPO / 'tideglass' / 'src'
includes = []
for name in ('vklayer', 'settings', 'core', 'proxy', 'sky', 'world', 'lights', 'gi', 'generated', 'stream', 'replay',
             'gamedata', 'shadows', 'water', 'overlay'):
    includes += ['-I', str(fp.SRC / name)]
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                *includes, '-I', str(tideglass), str(fp.TESTS / 'vklayer_water_settings.cpp'),
                str(tideglass / 'settings' / 'config.cpp'), str(tideglass / 'base' / 'log.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe), str(out / 'water.ini')], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
