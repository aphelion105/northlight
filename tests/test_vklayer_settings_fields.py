#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan layer panel filter (src/vklayer/layer_settings_fields.h)."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / ('vklayer-settings-fields' + ('.exe' if sys.platform == 'win32' else ''))
includes = []
for name in ('settings', 'core', 'proxy', 'sky', 'world', 'lights', 'gi', 'generated', 'stream', 'replay', 'gamedata',
             'shadows', 'water', 'overlay'):
    includes += ['-I', str(fp.SRC / name)]
includes += ['-I', str(fp.REPO / 'tideglass' / 'src')]
subprocess.run([str(fp.zig()), 'c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-DNORTHLIGHT_OVERLAY_VULKAN=1', *includes,
                str(fp.TESTS / 'vklayer_settings_fields.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
