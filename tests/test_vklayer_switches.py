#!/usr/bin/env python3
"""The Vulkan layer takes feature settings from the shared D3D9 files only: northlight.debug.ini keys and
NORTHLIGHT_VKLAYER_* variables are limited to the diagnostic allow-list (AC-6)."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]

AO_KEYS = {'near', 'far', 'fov', 'depthmax', 'live', 'debug', 'masks', 'hide', 'equipmentfogtrace',
           'tideglassmagmabracket'}
ENV_NAMES = {'MARKER', 'CAPTURE_AT', 'NEAR', 'FAR', 'FOV', 'DEPTH_MAX', 'AO_DEBUG', 'MASKS', 'HIDE',
             'LIVE_PROJECTION', 'SCAN_PROJECTION', 'GPU_FIXTURE', 'AURORA_CAPTURE', 'EQUIPMENT_FOG_TRACE',
             'SPELL_FOG_TRACE', 'MAGMA_RECEIVER_VIEW', 'TIDEGLASS_REFLECTION_VIEW', 'TIDEGLASS_MAGMA_BRACKET',
             'POINT_ATLAS', 'SKYCLOUD_VOLUME_UNAVAILABLE', 'WATER_SNAPSHOT', 'EVIDENCE',
             'NO_BLOOM', 'EFFECT_TIMING_PERIOD', 'GI_MEASURE',
             'GI_RAY_QUERY'}
ENV = re.compile(r'NORTHLIGHT_VKLAYER_([A-Z_]+)')
MACRO = re.compile(r'^\s*#\s*(define|ifdef|ifndef|if|elif|undef)\b')
SOURCE_SUFFIXES = {'.cpp', '.h', '.inl', '.vert', '.frag', '.comp'}
OTHER_FILES = ['scripts/benchmark_gameplay.py', 'scripts/launch_vulkan_layer.ps1', 'scripts/package_vulkan_layer.py',
               'scripts/build_vulkan_layer.py', 'tests/vklayer_gpu_build.py', 'tests/vklayer_gpu_harness.py',
               'tests/test_vklayer_dynamic_depth.py', 'tests/test_vklayer_gpu.py', 'tests/test_vklayer_gpu_atmosphere.py',
               'tests/test_vklayer_gpu_lighting.py', 'tests/test_vklayer_gpu_water.py', 'tests/test_vklayer_hdr_sky_gpu.py',
               'tests/vklayer_gpu.cpp', 'tests/vklayer_gpu_fixture.h', 'tests/vklayer_fog_gpu.py', 'tests/vklayer_sky_gpu.py',
               'tests/vklayer_receiver_gpu.py', 'tests/vklayer_terrain_weather_gpu.py',
               'tests/vklayer_wmo_gpu.py', 'tests/vklayer_water_split_gpu.py', 'tests/vklayer_rain_gpu.py', 'tests/test_gameplay_benchmark.py']


def env_names(path):
    found = set()
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if MACRO.match(line):
            continue
        for m in ENV.finditer(line):
            if line[max(0, m.start() - 2):m.start()] == '-D':
                continue
            found.add(m.group(1))
    return found


bad = []
logic = (ROOT / 'src/vklayer/vklayer_logic.h').read_text(encoding='utf-8')
for key in sorted(set(re.findall(r'key=="([a-z_]+)"', logic)) - AO_KEYS):
    bad.append(f'northlight.debug.ini key outside the allow-list in vklayer_logic.h: {key}')
for path in sorted((ROOT / 'src/vklayer').rglob('*')):
    if path.suffix in SOURCE_SUFFIXES:
        for name in sorted(env_names(path) - ENV_NAMES):
            bad.append(f'{path.relative_to(ROOT).as_posix()}: NORTHLIGHT_VKLAYER_{name}')
for rel in OTHER_FILES:
    for name in sorted(env_names(ROOT / rel) - ENV_NAMES):
        bad.append(f'{rel}: NORTHLIGHT_VKLAYER_{name}')
for rel in ('src/vklayer/vk_layer_northlight.cpp',):
    text = (ROOT / rel).read_text(encoding='utf-8')
    if re.search(r'terrainweather\s*=', text):
        bad.append(f'{rel}: readAoIni still accepts terrainweather')

if bad:
    print(f'{len(bad)} switch(es) outside the diagnostic allow-list:')
    print('\n'.join(bad))
    sys.exit(1)
print('vklayer switches ok')
