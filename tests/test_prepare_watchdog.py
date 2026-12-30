#!/usr/bin/env python3
# northlight-test: requires=zig
"""Exercise the renderer's prepare watchdog with simulated memory pressure and a stalled worker."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / ('prepare-watchdog' + ('.exe' if sys.platform == 'win32' else ''))
code = fp.src('world_shadow_experiment.inl').read_text(encoding='utf-8')
world = fp.src('world_renderer.h').read_text(encoding='utf-8')
guard = fp.src('world_memory_guard.inl').read_text(encoding='utf-8')
methods = code[code.index('    bool prepareOffload()'):code.index('    // The join, the first statement')]
# The frame boundary runs these pressure actions before evaluating terrain recovery.
pressure = guard[guard.index('    void updateRecoveryCacheLimits(){'):guard.index('        const bool blockedReplacement=')]
setter = guard[guard.index('    void setMemoryPressure('):]
assert setter.index('memoryPressure=on;') < setter.index('updateRecoveryCacheLimits();')
methods += pressure + '    }\n'
methods += world[world.index('    void retireProgram('):world.index('    // 0.3.177 (r83): the prepare worker.')]
register = world[world.index('    void registerShader(IDirect3DVertexShader9* shader,uint64_t hash){'):]
insert = register[register.index('if(submitted){') + len('if(submitted){'):register.index('CaptureShader metadata;')]
recycle = world[world.index('    void recycleReplay(Replay* raw){'):]
held = recycle[recycle.index('if(prepareHeld('):recycle.index('std::unique_ptr<Replay> p(raw);')]
(out / 'watchdog_methods.inc').write_text(methods, encoding='utf-8')
(out / 'watchdog_insert.inc').write_text(insert, encoding='utf-8')
(out / 'watchdog_recycle.inc').write_text(held, encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                  '-I', out, fp.TESTS / 'prepare_watchdog.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
