#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""Check native Tideglass water visibility and shoreline compositing on a real Vulkan device."""
import os
from pathlib import Path
import struct
import subprocess
import sys

from vklayer_fixture_files import scene_command

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
sys.path.insert(0, str(fp.SCRIPTS / 'shaders'))
from integrations.wowdecomp.build_vulkan_effects import shore_swash_source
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
# Compile the linked renderer's actual HLSL using its materialized register and sampler ABI.
shore_dir = out / 'shore'
fragment = shore_dir / 'TideglassShoreSwash.frag'
fragment.write_text(shore_swash_source(fp.REPO / 'tideglass', shore_dir), encoding='utf-8')
subprocess.run([*compiler, '-D', '--hlsl-dx9-compatible', '-e', 'main', fragment,
                '-o', shore_dir / 'native_shore.frag.spv'], check=True)
# This fragment reads SV_Position only. Keep the same triangle without exporting unused UVs.
vertex = shore_dir / 'shore.vert'
vertex.write_text((fp.SRC / 'vklayer/effect.vert').read_text().replace(
    'layout(location = 0) out vec2 effectUV;', 'vec2 effectUV;'), encoding='utf-8')
subprocess.run([*compiler, vertex, '-o', shore_dir / 'hdr_fullscreen.vert.spv'], check=True)
subprocess.run(scene_command(fp, layer.headers(None), exe), env=fp.zig_env(), check=True)

# Looking straight down. With a 1..256 clip range, the surface is about two yards
# away and the bottom about eight. Only the bottom is behind a caster five yards down.
BETWEEN = .5 - 5 / 384  # reversed world depth
ABOVE = .5 + 1 / 384
ACTOR = .5 + 5 / 4000  # forward caster depth
LIT = (1, 1, 1, 1)
cases = bytearray()
checks = []
W, H = 320, 180


def frame(name, expected, rows, textures, target=None):
    cases.extend(struct.pack('<I4f', target is not None, *(target or (0, 0, 0, 0))))
    for slot in range(16):
        texel = textures.get(slot, ())
        cases.extend(struct.pack('<4f', *(texel + (0,) * (4 - len(texel)))))
    for row in rows:
        cases.extend(struct.pack('<4f', *row))
    checks.append((name, expected))


def case(name, expected, *, swimming=False, moon=False, has_bed=True, secondary=False, detail=True,
         actor=False, other_actor=False, world=0, other_world=0, caster=ACTOR,
         sun_fade=1, moon_fade=1, surface_fade=1, material=1, bed=.875):
    rows = [(0, 0, 0, 0)] * 256
    rows[0], rows[1], rows[2] = (1 / W, 1 / H, 1, 256), (1, 1, 0, 0), (1, 0, 0, 0)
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
    frame(name, expected, rows, {0: (bed,), 1: (.5, material), 5: (world,), 6: (caster,),
                                 9: (other_world,), 12: (ACTOR,)})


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

# Flat, known sand just above or below the bank. Constant noise makes the
# 4-second wave synchronous across the image. Keep distinct destination alpha.
SAND = (.75, .5, .1875, .625)
WATER = (.0625, .3125, .75, .625)
RAIN = (.25, .25, .25, .625)


def shore(name, expected=None, *, height=.02, seconds=.27, tag=0x80, packed=0, material=None,
          offset=0, known=True, valid=True, waves=1, split=False, restore=False, changed=False):
    wet = height < 0
    raw = 1 - 1 / (4 - height)
    if material is None:
        material = int(wet)
    rows = [(0, 0, 0, 0)] * 256
    rows[0], rows[1], rows[2] = (0, 0, W, H), (1 / W, 1 / H, 0, 0), (256, 256, 0, 0)
    rows[3:9] = [(1, -1, 1, 1), (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, -1, 0), (0, 0, 4, 1), (0, 0, 0, 1)]
    rows[9], rows[11], rows[13] = (seconds, waves, 0, 0), (0, 0, 1, 0), (1, 1, 1, 0)
    rows[15], rows[21], rows[23], rows[33] = (80, 100, 1, 1), (0, 1, 1, 100), (0, 0, 0, 1), (0, 1, 0, 0)
    rows[26], rows[27] = (-76.8, -76.8, 1 / 153.6, 0), (1 / 1024, .15, 0, 0)
    rows[45], rows[80], rows[89] = (0, 0, 0, -1), (0, 0, packed, 0), (split, restore, 0, 0)
    target = RAIN if restore or changed else WATER if wet else SAND
    frame(name, expected, rows, {
        0: (.75 if wet else 1, material), 1: (raw,), 2: SAND, 3: target,
        7: (height, known), 8: (0, 0, (0 if wet else .6) if valid else -1, 0),
        10: (tag,), 11: (raw + offset,),
    }, target)


shore('dry crest')
shore('early drain', seconds=2)
shore('late drain', seconds=3.25)
shore('wet crest', WATER, height=-.02)
shore('wet ebb', height=-.02, seconds=2)
shore('ocean ebb', height=-.02, seconds=2, material=2, tag=0xa0, split=True)
shore('wrapped terrain', tag=0x10, packed=0x1a0)
shore('wrapped model', SAND, tag=0x10, packed=0x101)
shore('no terrain', SAND, tag=0)
shore('nearer object', SAND, offset=.0001)
shore('unknown seabed', SAND, known=False)
shore('invalid field', SAND, valid=False)
shore('waves disabled', SAND, waves=0)
shore('second dry pass', SAND, split=True)
shore('indoor bank', WATER, height=-.02, seconds=2, material=1.5)
shore('slime bank', WATER, height=-.02, seconds=2, material=3)
shore('unclassified draw', RAIN, changed=True)
shore('restore sand before wash', SAND, restore=True)
shore('keep inland rain', RAIN, restore=True, valid=False)

inputs = out / 'native-water.inputs'
inputs.write_bytes(cases)
env = {k: v for k, v in os.environ.items()
       if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_')) and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env.update(VK_LOADER_LAYERS_DISABLE='~implicit~', NORTHLIGHT_TEST_NATIVE_WATER_VISIBILITY=str(inputs))
logs = []
vk_validation.from_knob(env, logs=logs)
subprocess.run([exe, out / 'receiver', out], env=env, check=True, timeout=60)
measured = {}
for i, (name, expected) in enumerate(checks):
    pixels = (out / f'receiver{i}.fp16').read_bytes()
    assert len(pixels) == W * H * 8, f'{name} has a truncated frame'
    if expected is None:
        # These wave colours vary across GPUs. Validate spatial agreement
        # and compare the measured crest, trough and drain against controls.
        expected = measured[name] = struct.unpack_from('<4e', pixels)
        assert expected[3] == SAND[3], f'{name} changed destination alpha: {expected}'
    if pixels == struct.pack('<4e', *expected) * (W * H):
        continue
    for index, pixel in enumerate(struct.iter_unpack('<4e', pixels)):
        assert all(abs(a - b) <= .003 for a, b in zip(pixel, expected)), (
            f'{name} at pixel {index} gave {pixel}, expected {expected}')
vk_validation.check_logs(logs)
crest, early, late = (measured[key] for key in ('dry crest', 'early drain', 'late drain'))
ebb = measured['wet ebb']
print(f'Native shoreline crest {crest}, drain {early} to {late}, ebb {ebb}')
assert crest[0] + .1 < SAND[0] and crest[2] > early[2] + .03, 'Crest did not tint dry sand'
assert early[0] + .02 < late[0] < SAND[0], 'Exposed sand did not drain'
assert ebb[0] > .4 and ebb[2] < .32, 'Retreat did not expose the seabed'
assert measured['wrapped terrain'] == crest, 'Wrapped native terrain tag lost its swash'
assert measured['ocean ebb'] == ebb, 'Ocean or split flush lost wet ebb'
print(f'Native Vulkan water passed {len(checks)} full-frame visibility and shoreline checks')
