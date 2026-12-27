# northlight-test: requires=windows-gpu,zig,client
"""Exact SDR/HDR base-lighting comparison against neutral-map PCF."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp
from fixture_inputs import default_d3d9
from windows_gpu_guard import processes

parser = argparse.ArgumentParser(__doc__)
parser.add_argument('--backend', type=Path)
parser.add_argument('--output', type=Path)
parser.add_argument('--capture', type=Path)
args = parser.parse_args()
if args.backend is None:
    args.backend = default_d3d9()
if args.output is None:
    args.output = fp.output_dir() / 'run'
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=False)
manifest = json.loads((ROOT/'shaders/world-shader-build.json').read_text())['shaders']
general, specialized = (manifest[name] for name in ('WorldLighting', 'WorldLightingUnshadowed'))
assert not ({2, 3, 12} & set(specialized['samplers'])), 'Shadow textures remain in the unshadowed program'
assert specialized['static_instruction_slots'] < general['static_instruction_slots']
assert specialized['temporary_registers'] < general['temporary_registers']
if not args.capture:
    # Deterministic FGR inputs for the existing base pipeline. Exercise a
    # colored depth edge and open sky without a machine-specific F12 capture.
    args.capture = out / 'inputs'
    args.capture.mkdir()
    width, height = 640, 360
    def write_image(name, fmt, pixels):
        header = struct.pack('<5I', 0x31524746, width, height, fmt, 4)
        (args.capture / f'capture-1-{name}.fgr').write_bytes(header + pixels)
    scene = bytes(c for y in range(height) for x in range(width)
                  for c in (48 + x % 160, 16 + y % 160, 128 if x < width // 2 else 80, 255))
    write_image('scene', 21, scene)
    row = struct.pack('<f', .97) * (width // 2) + struct.pack('<f', .998) * (width // 2)
    write_image('depth', 114, struct.pack('<f', 1.) * (width * 60) + row * (height - 60))
    bank = [0.] * (79 * 4)
    bank[:12] = [1/width, 1/height, .1, 1000, 1., 1.6, 1., 0., 1., 1., 192., 1/64]
    bank[12:28] = [float(i % 5 == 0) for i in range(16)]
    bank[72:75] = [.15, .16, .18]
    bank[112:115] = [0., .6, .8]
    bank[116:119] = [.8, .7, .6]
    bank[132:136] = [width, height, width // 2, height // 2]
    (args.capture / 'capture-1-constants.f32').write_bytes(struct.pack('<316f', *bank))
# Use one binary and the production shader refusal path for the PCF control.
# The driver asserts successful draws with the expected shader on every warm
# frame. No second compiler or profiler run is needed for this comparison.
exe = out / 'unshadowed.exe'
sources = ['world_gi.cpp', 'world_mesh_plan.cpp', 'static_shadow_scene.cpp',
           'settings_overlay.cpp', 'settings_panel.cpp', 'imgui.cpp', 'imgui_draw.cpp',
           'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_dx9.cpp']
processes()
fp.build_fixture([fp.zig(), 'c++', '-target', fp.zig_target(), '-O2', '-UNDEBUG', '-std=c++17',
                '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
                '-DNORTHLIGHT_TEST_WORLD_ENCLOSING_STATE', '-DNORTHLIGHT_AO_BASE_TEST',
                '-DNORTHLIGHT_TEST_UNSHADOWED', *fp.test_include_flags(),
                ROOT/'tests/base_weather_pipeline_gpu.cpp', *(fp.src(name) for name in sources),
                '-luser32', '-luuid', '-o', exe], env=fp.zig_env(), log=out/'compile.log', timeout=600)
settings = out/'settings'
settings.mkdir()
(settings/'northlight-renderer.ini').write_bytes(b'[Renderer]\nSettingsOverlay=0\nExperimentalHDR=0\n')
images = {}
for label in ('reference', 'current'):
    processes()
    env = {k:v for k,v in os.environ.items() if not k.startswith(('NORTHLIGHT_', 'DXVK_'))}
    env.update(DISABLE_VULKAN_OBS_CAPTURE='1', DXVK_LOG_PATH=str(out))
    if label == 'reference':
        env['NORTHLIGHT_NEUTRAL_PCF'] = '1'
    inputs = [args.capture.resolve() / ('capture-1-' + item) for item in
              ('scene.fgr', 'depth.fgr', 'constants.f32')]
    subprocess.run([exe, args.backend.resolve(), settings, *inputs, out/label],
                   env=env, cwd=out, check=True, timeout=180)
    images[label] = {}
    for mode in ('sdr', 'hdr'):
        for suffix in ('', '-lighting', '-distance', '-fog'):
            name = mode + suffix + '.fgr'
            path = out / (label + '-' + name)
            if suffix == '-fog' and not path.exists():
                continue  # The fog target is optional when fog is off.
            data = path.read_bytes()
            magic, width, height, fmt, bpp = struct.unpack_from('<5I', data)
            assert magic == 0x31524746 and width and height and len(data) == 20 + width*height*bpp
            if suffix in ('', '-lighting'):
                assert any(data[20:]), name
            images[label][name] = hashlib.sha256(data).hexdigest()
(out/'comparison.json').write_text(json.dumps(images, indent=2) + '\n')
assert images['reference'] == images['current'], 'Unshadowed lighting differs from neutral-map PCF'
print('WORLD_UNSHADOWED_LIGHTING_PASS color=exact lighting=exact distance=exact SDR=1 HDR=1')
