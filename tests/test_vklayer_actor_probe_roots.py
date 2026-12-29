#!/usr/bin/env python3
# northlight-test: requires=zig
"""Check the Vulkan probe request's replay cache across map and settings changes."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
vk = fp.SRC / 'vklayer'
state = (vk / 'probe_gi_state.h').read_text(encoding='utf-8')
host = (vk / 'vk_layer_northlight.cpp').read_text(encoding='utf-8')
start = state.index('    // Actor roots read from the replay')
(out / 'probe_root_state.inc').write_text(state[start:state.index('    ~ProbeGi()', start)], encoding='utf-8')
start = host.index('\n', host.index('    const auto auroraGiSource=auroraRadiancePoll('))
(out / 'probe_root_call.inc').write_text(host[start:host.index('    const bool appearanceWanted=', start)], encoding='utf-8')
exe = out / ('actor-probe-roots' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', vk, *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_actor_probe_roots.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30)
