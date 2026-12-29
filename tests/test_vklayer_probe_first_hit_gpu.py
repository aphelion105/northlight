#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan,ray-query timing prebuild slow
"""Hardware first hits (probe_first_hit.comp, probe_first_hit.h) against the CPU solver in world_gi.cpp.

Every accepted ray and every finished probe must match the CPU bit for bit. The one exception is a ray aimed at an
edge that also grazes the triangle's plane (see ProbeHitMargin): those are counted, and only a few may differ.
Timings are reported, not asserted.
The recorded workloads need the client's world cache and are left out without it.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO/'scripts'))
import build_vulkan_layer as layer  # noqa: E402
import vk_validation  # noqa: E402

# name, map, position, step: 0 is a cold window, else the yards moved from an already solved one.
WORKLOADS = [
    ('stormwind-cold', 'Azeroth', (-8833, 626, 94), 0),
    ('goldshire-cold', 'Azeroth', (-9464, 62, 56), 0),
    ('darkshire-cold', 'Azeroth', (-10560, -1170, 28), 0),
    ('orgrimmar-cold', 'Kalimdor', (1629, -4373, 31), 0),
    ('dalaran-cold', 'Northrend', (5804, 624, 648), 0),
    ('stormwind-step', 'Azeroth', (-8833, 626, 94), 16),
    ('goldshire-step', 'Azeroth', (-9464, 62, 56), 16),
]

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--runs', type=int, default=9)
parser.add_argument('--rays', type=int, default=48)
parser.add_argument('--bounces', type=int, default=3)
args = parser.parse_args()

out = fp.output_dir()/'probe-first-hit-gpu'
generated = out/'generated'
generated.mkdir(parents=True, exist_ok=True)
layer.compile_probe_first_hit(layer.glslang(None), generated)
exe = out/'probe-first-hit-gpu.exe'
command = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', *fp.test_include_flags(),
           '-I', str(fp.SRC/'vklayer'), '-I', str(generated), '-I', str(layer.headers(None)),
           str(Path(__file__).with_suffix('.cpp')), str(fp.src('world_gi.cpp')), '-o', str(exe)]
fp.build_fixture(command, env=fp.zig_env(), log=out/'compile.log')
fp.build_only_done()

env = {k: v for k, v in os.environ.items() if k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'   # overlays and ReShade stay out
logs = []


def run(*arguments):
    result = subprocess.run([str(exe), *map(str, arguments)], env=vk_validation.from_knob(dict(env), logs=logs),
                            capture_output=True, text=True, timeout=1800)
    print(result.stdout+result.stderr, end='', flush=True)
    return result


report = []
result = run('synthetic')
assert result.returncode == 0 and 'FIRST_HIT_GPU_DONE' in result.stdout, f'synthetic scenes failed ({result.returncode})'
report.append(result.stdout)
cache = fp.world_cache(required=False)
for name, map_name, position, step in WORKLOADS if cache else []:
    result = run('workload', cache, args.runs, args.rays, args.bounces, name, map_name, *position, step)
    assert result.returncode == 0 and 'FIRST_HIT_GPU_DONE' in result.stdout, f'{name} failed ({result.returncode})'
    report.append(result.stdout)
if not cache:
    print('SKIP sub-case: recorded workloads and timings (need the client world cache)')
vk_validation.check_logs(logs)
(out/'report.txt').write_text(''.join(report))
(out/'validation.json').write_text(json.dumps(dict(pass_=True, runs=args.runs, rays=args.rays, bounces=args.bounces,
                                                   workloads=bool(cache)), indent=2)+'\n')
print('PROBE_FIRST_HIT_GPU_PASS: accepted hits and lighting match the CPU, apart from the GRAZING edge rays counted above')
