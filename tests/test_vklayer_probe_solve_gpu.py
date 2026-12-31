#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan,ray-query timing prebuild slow
"""Exact GPU probe checks and recorded workload timings. No held-out numerical comparisons."""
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

out = fp.output_dir()/'probe-solve-gpu'
generated = out/'generated'
generated.mkdir(parents=True, exist_ok=True)
layer.compile_gpu_probe_solve(layer.glslang(None), generated)
exe = out/'probe-solve-gpu.exe'
# Instrument the CPU entry points in this fixture only. Leave tracePlane alone.
source = fp.src('world_gi.cpp').read_text(encoding='utf-8')
for signature in ('RayHit BVH::trace(', 'bool BVH::surfaceHit(', 'bool BVH::occluded('):
    assert source.count(signature) == 1
    start = source.index('{', source.index(signature)) + 1
    source = source[:start] + '++transportCalls;' + source[start:]
instrumented = generated/'probe_solve_reference.cpp'
instrumented.write_text('#include <atomic>\nstd::atomic<unsigned> transportCalls{};\n' + source, encoding='utf-8')
command = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', *fp.test_include_flags(),
           '-I', str(fp.SRC/'vklayer'), '-I', str(generated), '-I', str(layer.headers(None)),
           str(Path(__file__).with_suffix('.cpp')), str(instrumented), '-o', str(exe)]
fp.build_fixture(command, env=fp.zig_env(), log=out/'compile.log')
fp.build_only_done()

env = {k: v for k, v in os.environ.items() if k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'   # overlays and ReShade stay out
if not os.environ.get(vk_validation.KNOB):
    os.environ[vk_validation.KNOB] = str((out/'validation').resolve())
logs = []


def run(*arguments):
    result = subprocess.run([str(exe), *map(str, arguments)], env=vk_validation.from_knob(dict(env), logs=logs),
                            capture_output=True, text=True, timeout=1800)
    print(result.stdout+result.stderr, end='', flush=True)
    return result


report = []
result = run('synthetic')
assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'synthetic scenes failed ({result.returncode})'
report.append(result.stdout)
cache = fp.world_cache(required=False)
for name, map_name, position, step in WORKLOADS if cache else []:
    result = run('workload', cache, args.runs, args.rays, args.bounces, name, map_name, *position, step)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{name} failed ({result.returncode})'
    report.append(result.stdout)
assert cache, 'Recorded probe workloads require the world cache'
assert len(logs) == len(report)
vk_validation.check_logs(logs)
(out/'report.txt').write_text(''.join(report))
(out/'validation.json').write_text(json.dumps(dict(pass_=True, runs=args.runs, rays=args.rays, bounces=args.bounces,
                                                   workloads=bool(cache)), indent=2)+'\n')
print('PROBE_SOLVE_GPU_PASS: exact checks, GPU completions and memory budget passed')
