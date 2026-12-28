#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""Check the native Tideglass surface and underwater shadow channels on a real Vulkan device."""
import os
from pathlib import Path
import struct
import subprocess
import sys

from vklayer_fixture_files import scene_command

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
import build_vulkan_layer as layer
import vk_validation

out = fp.output_dir()
exe = out / 'native-water-gpu.exe'
native = fp.SCRIPTS / 'integrations/wowdecomp/shaders'
compiler = [str(layer.glslang(None)), '-V', '-Os', '--target-env', 'vulkan1.0', '--spirv-val',
            '-I' + str(fp.REPO / 'shaders'), '-I' + str(native)]
subprocess.run([*compiler, fp.SRC / 'vklayer/effect.vert', '-o', out / 'hdr_fullscreen.vert.spv'], check=True)
subprocess.run([*compiler, '-DWATER_SURFACE_VISIBILITY=1', native / 'StaticSunComposite.frag',
                '-o', out / 'native_water.frag.spv'], check=True)
subprocess.run(scene_command(fp, layer.headers(None), exe), env=fp.zig_env(), check=True)

# Looking straight down. With a 1..256 clip range, the surface is about two yards
# away and the bottom about eight. Only the bottom is behind a caster five yards down.
BETWEEN = .5 - 5 / 384  # reversed world depth
ABOVE = .5 + 1 / 384
ACTOR = .5 + 5 / 4000  # forward caster depth
LIT = (1, 1, 1, 1)
cases = bytearray()
checks = []


def case(name, expected, *, swimming=False, moon=False, has_bed=True, secondary=False, detail=True,
         actor=False, other_actor=False, world=0, other_world=0, caster=ACTOR,
         sun_fade=1, moon_fade=1, surface_fade=1, material=1, bed=.875):
    rows = [(0, 0, 0, 0)] * 256
    rows[0], rows[1], rows[2] = (0, 0, 1, 256), (1, 1, 0, 0), (1, 0, 0, 0)
    rows[3:6] = [(1, 0, 0, 0), (0, 1, 0, 0), (0, 0, -1, 0)]
    for start in (7, 10, 85, 94):
        scale = 1 / 384 if start in (7, 85) else -1 / 4000
        rows[start:start + 3] = [(.02, 0, 0, 0), (0, .02, 0, 0), (0, 0, scale, .5)]
    rows[14] = (1, actor, 1, detail)
    rows[21] = (1, 0, 2, 0)
    rows[38] = rows[101] = (52, 70, 240, 288)
    rows[76] = (surface_fade, 1, moon, 0)
    rows[100], rows[102] = (0, 0, 0, secondary), (0, 0, other_actor, detail)
    rows[109] = (swimming, has_bed, sun_fade, moon_fade)
    # One clear value per input channel, then the native effect register buffer.
    cases.extend(struct.pack('<7f', bed, .5, material, world, caster, other_world, ACTOR))
    for row in rows:
        cases.extend(struct.pack('<4f', *row))
    checks.append((name, expected))


# RG is surface visibility (sun, moon), BA is the opaque receiver under the surface.
case('open water', LIT)
case('static between surface and bottom', (1, 1, 0, 1), world=BETWEEN)
case('static above water', (0, 1, 0, 1), world=ABOVE)
case('detail caster between surface and bottom', (1, 1, 0, 1), actor=True)
case('ordinary caster between surface and bottom', (1, 1, 0, 1), actor=True, detail=False)
case('actor above water', (0, 1, 0, 1), actor=True, caster=.499)
case('same caster disabled', LIT, caster=.499)
case('empty actor map', LIT, actor=True, caster=1)
case('independent fades', (.75, 1, .5, 1), world=ABOVE, sun_fade=.5, surface_fade=.25)
case('primary moon', (1, 0, 1, .25), moon=True, actor=True, caster=.499, sun_fade=.5, moon_fade=.75)
case('secondary moon actor', (1, 1, 1, .5), secondary=True, other_actor=True, moon_fade=.5)
case('secondary moon static', (1, 0, 1, 0), secondary=True, other_world=ABOVE)
case('secondary sun', (1, 1, .25, 1), moon=True, secondary=True, other_actor=True, sun_fade=.75)
case('both sources', (0, 0, .5, .25), secondary=True, world=ABOVE, other_world=ABOVE, sun_fade=.5, moon_fade=.75)
case('missing opaque depth', (0, 1, 1, 1), has_bed=False, world=ABOVE)
case('foreground', (0, 1, 1, 1), world=ABOVE, bed=.25)
case('far clip', (0, 1, 1, 1), world=ABOVE, bed=1)
case('ocean', (1, 1, 0, 1), world=BETWEEN, material=2)
case('other liquid', LIT, world=ABOVE, material=3)
case('no liquid', LIT, world=ABOVE, material=0)

# A swimmer reads the selected source from R alone, even at moonrise.
case('swimming static', (0, 1, 1, 1), swimming=True, world=BETWEEN)
case('swimming actor', (0, 1, 1, 1), swimming=True, actor=True)
case('swimming disabled caster', LIT, swimming=True)
case('swimming primary fade', (.75, 1, 1, 1), swimming=True, moon=True, actor=True, sun_fade=.25, moon_fade=.75)
case('swimming sky', LIT, swimming=True, world=ABOVE, bed=1)

inputs = out / 'native-water.inputs'
inputs.write_bytes(cases)
env = {k: v for k, v in os.environ.items()
       if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_')) and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env.update(VK_LOADER_LAYERS_DISABLE='~implicit~', NORTHLIGHT_TEST_NATIVE_WATER_VISIBILITY=str(inputs))
logs = []
vk_validation.from_knob(env, logs=logs)
subprocess.run([exe, out / 'receiver', out], env=env, check=True, timeout=60)
for i, (name, expected) in enumerate(checks):
    pixels = (out / f'receiver{i}.fp16').read_bytes()
    assert len(pixels) == 320 * 180 * 8, f'{name} has a truncated visibility frame'
    if pixels == struct.pack('<4e', *expected) * (320 * 180):
        continue
    for index, pixel in enumerate(struct.iter_unpack('<4e', pixels)):
        assert all(abs(a - b) <= .003 for a, b in zip(pixel, expected)), (
            f'{name} at pixel {index} gave {pixel}, expected {expected}')
vk_validation.check_logs(logs)
print(f'Native Vulkan water visibility passed {len(checks)} full-frame checks')
