#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Vulkan layer water.ini snapshots and capture demand (src/vklayer/water_frame_settings.h)."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
# Exercise the real frame boundary and service acknowledgement without a device,
# panel thread or allocation failures elsewhere in the test process.
live = fp.src('layer_settings.inl').read_text(encoding='utf-8')
service = fp.src('settings_service.h').read_text(encoding='utf-8')
start = service.index('    std::shared_ptr<const Update> after(')
(out / 'vklayer_settings_ack.inl').write_text(service[start:service.index('\n};', start)], encoding='utf-8')
start = live.index('std::atomic<bool> layerMasterOff')
(out / 'vklayer_settings_poll.inl').write_text(live[start:live.index('    s.bloomStrength', start)] + '\n}\n',
                                               encoding='utf-8')
exe = out / 'vklayer-water-settings.exe'
tideglass = fp.REPO / 'tideglass' / 'src'
includes = []
for name in ('vklayer', 'settings', 'core', 'proxy', 'sky', 'world', 'lights', 'gi', 'generated', 'stream', 'replay',
             'gamedata', 'shadows', 'water', 'overlay'):
    includes += ['-I', str(fp.SRC / name)]
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                *includes, '-I', str(out), '-I', str(tideglass), str(fp.TESTS / 'vklayer_water_settings.cpp'),
                str(tideglass / 'settings' / 'config.cpp'), str(tideglass / 'base' / 'log.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe), str(out / 'water.ini')], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
