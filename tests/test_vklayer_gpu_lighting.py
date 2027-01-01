#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py slow
"""Vulkan weather, cached geometry, shadows, local lights and indirect lighting."""
from pathlib import Path
from shutil import copy2
import json
import os
import re
import struct

from vklayer_gpu_harness import (H, SKY_ROWS, W, WHITE, exe, fixture_dir, layer_dir, manifest_shaders, out,
                                 private_layer, run, run_parallel, shaders, sun_frames, write_probe_lamp,
                                 write_probe_reflector, write_world_geometry, validation_logs, vk_validation)
from vklayer_terrain_weather_gpu import check_terrain_weather  # noqa: E402
from vklayer_blob_gpu import check_blob_decal  # noqa: E402
from vklayer_composite_fog_gpu import check_composite_fog  # noqa: E402
from vklayer_weather_texture_gpu import check_weather_textures  # noqa: E402
from vklayer_wmo_gpu import check_wmo_cavity  # noqa: E402
from vklayer_receiver_gpu import check_receiver_marks  # noqa: E402
from vklayer_golden_gpu import check_gates_off  # noqa: E402
from vklayer_lamp_shadow_gpu import check_lamp_shadows  # noqa: E402
from vklayer_ray_query_gpu import check_ray_query_gi  # noqa: E402

# Exercise the player pass on the GPU with a known camera, fog colour and range.
# Only this second build can supply the frame inputs normally read from the game.
check_wmo_cavity(out, exe, fixture_dir, validation_logs=validation_logs)
check_wmo_cavity(out / 'wmo-shadowed', exe, fixture_dir, shadowed=True, validation_logs=validation_logs)
check_blob_decal(out, exe, fixture_dir, validation_logs=validation_logs)
check_weather_textures(out, exe, fixture_dir, validation_logs=validation_logs)
if stock_terrain := os.environ.get('NORTHLIGHT_TEST_STOCK_TERRAIN_SHADERS'):
    check_terrain_weather(out / 'terrain-production', exe, layer_dir, Path(stock_terrain), validation_logs=validation_logs)
    check_terrain_weather(out / 'terrain-fixture', exe, fixture_dir, Path(stock_terrain), auto_fixture=True, validation_logs=validation_logs)

# A shared pixel program does not identify snow. Snow and sand require
# their respective vertex records. Keep other scene effects disabled.
manifest = shaders / 'manifest.txt'
original = manifest.read_bytes()
weather_options = dict(quads=True, ao_strength=0, haze=0, masks=0)


def weather_shaders(key, stage, name):
    profile, module = ('vs_3_0', 'quad.vert.spv') if stage == 'vertex' else ('ps_3_0', 'quad.frag.spv')
    return manifest_shaders(f'weather-{key}', original + f'record abc {stage} {profile} {module}\nname {name}:0\n'.encode('ascii'))


def weather_pixels(frame):
    assert all(p[3] == WHITE[3] for row in frame for p in row)
    return sum(p != WHITE for row in frame for p in row)


def lens_layer(tag, *, fire=False, roof=False, wall=False):
    layer_path, cache_root = private_layer(f'lens-{tag}')
    z = 5 if roof else -2
    vertices = [(-10, -10, z), (10, -10, z), (10, 10, z), (-10, 10, z)]
    if wall:
        vertices += [(1, -2, -2), (1, 2, -2), (1, 2, 2), (1, -2, 2)]
    triangles = [(index, index + 1, index + 2, 0) for index in range(0, len(vertices), 4)]
    triangles += [(index, index + 2, index + 3, 0) for index in range(0, len(vertices), 4)]
    cache = write_world_geometry(vertices, triangles, cache_root=cache_root)
    lights = struct.pack('<4s3I', b'FGL1', 2, 48, int(fire))
    if fire:
        lights += struct.pack('<8fQII', 2, 0, 0, 10, .3, .1, 0, 8, 1, 3, 4)
    (cache / 'lights' / 'Kalimdor.fgl').write_bytes(lights)
    return layer_path


sh_ps_snow = weather_shaders('ps-snow', 'pixel', 'snowpoint')
sh_ps_rain = weather_shaders('ps-rain', 'pixel', 'rain')
sh_vs_snow = weather_shaders('vs-snow', 'vertex', 'snowpoint')
sh_vs_sand = weather_shaders('vs-sand', 'vertex', 'sand')
# D3D9's WeatherWindDirection default (360) follows the game's wind; the fixture has none, so pin a heading.
lens_options = dict(**weather_options, haze_scene='lens', snow_lens=0, quality={'WeatherWindDirection': 0})
lens_outdoors = lens_layer('outdoors')
lens_fire = lens_layer('fire', fire=True)
lens_screened = lens_layer('screened', fire=True, wall=True)
lens_roof = lens_layer('roof', roof=True)

((ps_snow_frame, ps_snow_log),
 (rain_frame, rain_log), (rain_dry, rain_dry_log),
 (snow_frame, snow_log), (snow_dry, snow_dry_log), (frost, frost_log),
 (cold, cold_log), (warm, warm_log), (screened, screened_log), (sheltered, sheltered_log),
 (_, roof_rain_log), (_, exposed_rain_log),
 (sand_frame, sand_log), (sand_attachment, attachment_log), (sand_dry, sand_dry_log)) = run_parallel([
    (3, dict(shaders_dir=sh_ps_snow, **weather_options)),
    (3, dict(shaders_dir=sh_ps_rain, **weather_options)),
    (3, dict(shaders_dir=sh_ps_rain, rain_lens=0, **weather_options)),
    (3, dict(shaders_dir=sh_vs_snow, snow_frost=0, **weather_options)),
    (3, dict(shaders_dir=sh_vs_snow, snow_lens=0, snow_frost=0, **weather_options)),
    (3, dict(shaders_dir=sh_vs_snow, snow_lens=0, frost_warmup=True, **weather_options)),
    (3, dict(shaders_dir=sh_vs_snow, directory=lens_outdoors, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_vs_snow, directory=lens_fire, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_vs_snow, directory=lens_screened, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_vs_snow, directory=lens_roof, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_ps_rain, directory=lens_roof, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_ps_rain, directory=lens_outdoors, frost_warmup=True, **lens_options)),
    (3, dict(shaders_dir=sh_vs_sand, **weather_options)),
    (3, dict(shaders_dir=sh_vs_sand, attachment_only_view=True, **weather_options)),
    (3, dict(shaders_dir=sh_vs_sand, sand_lens=0, **weather_options)),
])

assert weather_pixels(ps_snow_frame) == 0 and 'SNOWLENS active' not in ps_snow_log and 'RAINLENS active' not in ps_snow_log
assert 4 < weather_pixels(rain_frame) < W*H//8 and 'RAINLENS active' in rain_log
assert weather_pixels(rain_dry) == 0 and 'RAINLENS active' not in rain_dry_log
assert weather_pixels(snow_frame) > 4 and 'SNOWLENS active' in snow_log and 'RAINLENS active' not in snow_log
assert weather_pixels(snow_dry) == 0 and 'SNOWLENS active' not in snow_dry_log
assert weather_pixels(frost) > 4 and 'FROST active' in frost_log and 'SNOWLENS active' not in frost_log
assert all(p == WHITE for row in frost[H*2//5:H*3//5] for p in row[W*2//5:W*3//5])
assert any(p != WHITE for row in frost[:12] for p in row)
assert 'WEATHERLENS exposure=outdoors' in cold_log and 'FROST active' in cold_log
assert 'SNOWLENS fire heat=0.879' in warm_log
assert 'WEATHERLENS exposure=outdoors' in screened_log and 'SNOWLENS fire heat=' not in screened_log
assert 'WEATHERLENS exposure=sheltered' in sheltered_log and 'FROST active' not in sheltered_log
def frost_coverage(frame):
    return sum(pixel[2] < control[2] for row, base in zip(frame, sheltered) for pixel, control in zip(row, base))
assert frost_coverage(cold) > 20 and frost_coverage(screened) > 20
assert frost_coverage(warm) < .75*min(frost_coverage(cold), frost_coverage(screened))
assert all(pixel[3] == control[3] for frame in (cold, warm, screened)
           for row, base in zip(frame, sheltered) for pixel, control in zip(row, base))
assert 'WEATHERLENS exposure=sheltered' in roof_rain_log and 'RAINLENS active' not in roof_rain_log
assert 'WEATHERLENS exposure=outdoors' in exposed_rain_log and 'RAINLENS active' in exposed_rain_log
assert weather_pixels(sand_frame) > W*H//100 and 'SANDLENS active' in sand_log and 'sand veil' in sand_log and 'sand grains' in sand_log
assert 'WORLD_INJECT boundary=ui' in attachment_log and 'SANDLENS active' in attachment_log, attachment_log[-1800:]
assert weather_pixels(sand_attachment) > W*H//100, 'sand must work without sampling the world attachment'
assert weather_pixels(sand_dry) == 0 and 'SANDLENS active' not in sand_dry_log

# The caster is present only in the world cache. It projects onto a separate
# opaque plane in the synthetic world image.
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)])
shadow_options = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0)


def contact_frame(label, **options):
    settings = dict(shadow_options, haze_scene='static-sun-contact', static_shadows=125,
                    actor_detail=0, sun_direction='0.18,0.9165,0.357')
    settings.update(options)
    frame, log = run(3, **settings)
    route = 'WORLDLIGHTING entry=' if settings.get('catalogue_lamps') else 'STATICSUN active'
    assert any(route in line and f"contacts={settings.get('contact_shadows', 1)}" in line
               for line in log.splitlines()), log[-1500:]
    assert frame[130][160] != frame[130][140], 'missing upright'
    crop = bytes(c for row in frame[100:170] for pixel in row[110:210] for c in pixel[2::-1])
    (out / f'{label}.ppm').write_bytes(b'P6\n100 70\n255\n' + crop)
    def mean(x):
        return sum(sum(pixel[2::-1]) for pixel in frame[151][x:x+7]) / 21
    levels = [mean(x) for x in (147, 166, 120)]
    (out / f'{label}.json').write_text(json.dumps(levels))
    if settings.get('catalogue_lamps'):
        assert ('STATICSUN active' if 'deferred' in label else 'WORLDCOMPOSITE active') in log
    return levels, frame


for route, lamps in [('fallback', 0), ('primary', 1)]:
    # The shipped Quality preset must match an explicit opt-in on both routes.
    _, default_frame = contact_frame(route+'-default', catalogue_lamps=lamps)
    base, contact_base = contact_frame(route, catalogue_lamps=lamps, contact_shadows=0)
    repeat, disabled = contact_frame(route+'-repeat', catalogue_lamps=lamps, contact_shadows=0)
    assert contact_base == disabled
    noise = max(abs(a-b) for a, b in zip(base, repeat))
    enabled, shaded = contact_frame(route+'-enabled', catalogue_lamps=lamps, contact_shadows=1)
    assert default_frame == shaded
    assert base[0] - enabled[0] > noise, (route, base, enabled, noise)
    assert max(abs(a-b) for a, b in zip(base[1:], enabled[1:])) <= noise, (route, base, enabled)

    assert contact_base[:90] == shaded[:90]
    print(route, base, enabled, noise)
    for weight in (0, .25, .5, .75, 1):
        args = dict(catalogue_lamps=lamps, skyclouds=0, soft_shadows=0,
                    test_env={'NORTHLIGHT_TEST_CONTACT_MOON': str(weight)})
        off, _ = contact_frame(f'{route}-{weight}-off', contact_shadows=0, **args)
        on, _ = contact_frame(f'{route}-{weight}-on', contact_shadows=1, **args)
        change = [a-b for a, b in zip(off, on)]
        assert abs(change[2]) <= noise, (route, weight, change)
        for side in (0, 1):
            active = (weight > 0 if side else weight < 1) if lamps else side == int(weight > .5)
            assert (change[side] > noise) == active, (route, weight, change)
    for variant, override in [('detail', dict(actor_shadows=1, actor_detail=1)),
                              ('coarse', dict(shadow_direction_steps=256, static_shadow_far=0)),
                              ('weak', dict(static_shadows=60))]:
        args = dict(override, catalogue_lamps=lamps, sun_direction='0.18,-0.9165,0.357')
        off, _ = contact_frame(f'{route}-{variant}-off', contact_shadows=0, **args)
        on, _ = contact_frame(f'{route}-{variant}-on', contact_shadows=1, **args)
        assert off[1] - on[1] > noise and off[0] == on[0] and off[2] == on[2], (variant, off, on)
        if variant == 'weak':
            assert off[1] - on[1] < base[0] - enabled[0]
    # At actual cascade distances the post is subpixel. Isolate coverage on the same receivers.
    for near, far, fraction in [(.81, .4, 1), (.81, -1, .5), (.95, -1, 0), (1.1, .94, .5), (1.1, 1.1, 0)]:
        args = dict(catalogue_lamps=lamps, test_env={'NORTHLIGHT_TEST_CONTACT_COVERAGE': f'{near},{far}'})
        key = f'{route}-coverage-{near}-{far}'
        off, _ = contact_frame(key+'-off', contact_shadows=0, **args)
        on, _ = contact_frame(key+'-on', contact_shadows=1, **args)
        drop = off[0] - on[0]
        expected = fraction * (base[0] - enabled[0])
        assert abs(drop - expected) <= (1 if fraction else noise), (key, drop, expected)
    if not lamps:
        for flag, reference in [(0, contact_base), (1, shaded)]:
            _, deferred = contact_frame(f'deferred-{flag}', catalogue_lamps=1, contact_shadows=flag,
                                        test_env={'NORTHLIGHT_TEST_DEFERRED_SUN': '1'})
            assert deferred == reference, 'deferred fallback applied lighting twice'


contact_options = dict(shadow_options, haze_scene='static-sun-contact', static_shadows=125,
                       actor_detail=0, sun_direction='0.18,0.9165,0.357', catalogue_lamps=1)
for initial in (0, 1):
    frames = {}
    _, toggle_log = run(3, **contact_options, contact_shadows=initial, sun_step='contact', sun_frames_out=frames,
                        test_env={'NORTHLIGHT_TEST_CONTACT_TOGGLE': '1'})
    resets = [line.split('LIGHTHISTORY ')[1].split()[0] for line in toggle_log.splitlines() if 'LIGHTHISTORY ' in line]
    assert resets == ['reset', 'accepted', 'reset'], resets
    fresh = contact_base if initial else shaded
    assert frames['.sunend'] == bytes(c for row in fresh for pixel in row for c in pixel), initial

for off_options in [dict(static_shadows=0), dict(shadow_provider=0), dict(native_shadow_on=1)]:
    args = dict(contact_options, **off_options)
    before, _ = run(3, **args, contact_shadows=0)
    after, _ = run(3, **args, contact_shadows=1)
    assert before == after, off_options

for tide in (0, 1):
    root = out / f'contact-water-{tide}'
    root.mkdir(exist_ok=True)
    (root / 'water.ini').write_text('[Water]\nEnable=1\nSurface=1\nAnimationSeconds=2.75\nTestRain=0\n')
    args = dict(contact_options, settings_root=root, water_scene='surface-contact', tideglass_surface=tide)
    before, wet_log = run(3, **args, contact_shadows=0)
    after, _ = run(3, **args, contact_shadows=1)
    assert before[151][148] != contact_base[151][148], 'missing water strip'
    assert all(before[y][148:150] == after[y][148:150] for y in range(143, 160)), tide
    assert before[151][152:156] != after[151][152:156], tide
    if tide:
        assert 'TIDEGLASS surface active' in wet_log, wet_log[-1200:]

contact_layer, contact_cache = private_layer('contact-lamp')
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=contact_cache)
(contact_cache / 'lights').mkdir(exist_ok=True)
(contact_cache / 'lights/Kalimdor.fgl').write_bytes(
    b'FGL1' + struct.pack('<3I', 2, 48, 1) + struct.pack('<8fQII', 4, -.2, 0, .8, .2, .08, 1, 6, 1, 3, 0))
lamp_args = dict(contact_options, directory=contact_layer, local_lighting_view=1)
lamp_off, lamp_contact_log = run(3, **lamp_args, contact_shadows=0)
lamp_on, _ = run(3, **lamp_args, contact_shadows=1)
assert 'LOCALLIGHTS active' in lamp_contact_log and any(pixel[2] > 0 for pixel in lamp_off[151][147:154])
assert lamp_off == lamp_on, 'contact shading changed lamp attenuation'

ao_options = dict(shadow_options, ao_strength=100)
tall_layer, tall_cache = private_layer('sun-fade-tall')
write_world_geometry([(24, -4, -60), (24, 4, -60), (24, 4, 18), (24, -4, 18)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=tall_cache)
tall_options = dict(shadow_options, directory=tall_layer)
sf_step_1, sf_still_1, sf_step_0, sf_still_0, sf_steady, sf_jumped = {}, {}, {}, {}, {}, {}

((clear, clear_log), (shadowed, shadow_log), (lighting_shadowed, lighting_log), (gi_shadowed, gi_log),
 (_, history_log), (_, jump_log), (_, native_log), (_, provider_log),
 (buffer_v2, _), (buffer_v3, _), (unlit, _),
 (ao_clear, _), (ao_shadowed, order_log),
 (soft_frame, _), (hard_frame, _), (weak_frame, _), (zero_frame, _), (wide_frame, _), (tight_frame, _),
 (step_1_first, step_1_log), (still_1_first, still_1_log),
 (step_0_first, step_0_log), (still_0_first, still_0_log),
 (steady_first, _), (jumped_first, _)) = run_parallel([
    (3, dict(static_shadows=0, **shadow_options)),
    (3, dict(static_shadows=125, **shadow_options)),
    (3, dict(static_shadows=125, catalogue_lamps=1, **shadow_options)),
    (3, dict(static_shadows=125, probe_gi=1, **shadow_options)),
    (3, dict(sun_step='same', sun_frames_out={}, static_shadows=125, catalogue_lamps=1, **shadow_options)),
    (3, dict(sun_step='same', sun_frames_out={}, static_shadows=125, catalogue_lamps=1, light_history_jump=50, **shadow_options)),
    (3, dict(static_shadows=125, native_shadow_on=1, **shadow_options)),
    (3, dict(static_shadows=125, shadow_provider=0, pivot_correction=0, cache_slices=2, **shadow_options)),
    (3, dict(static_shadows=125, catalogue_lamps=1, local_lighting_view=2, **shadow_options)),
    (3, dict(static_shadows=125, catalogue_lamps=1, local_lighting_view=3, **shadow_options)),
    (3, dict(static_shadows=0, catalogue_lamps=1, local_lighting_view=2, **shadow_options)),
    (3, dict(static_shadows=0, **ao_options)),
    (3, dict(static_shadows=125, **ao_options)),
    (3, dict(static_shadows=125, soft_shadows=1, **shadow_options)),
    (3, dict(static_shadows=125, soft_shadows=0, **shadow_options)),
    (3, dict(static_shadows=20, **shadow_options)),
    (3, dict(static_shadows=0, **shadow_options)),
    (3, dict(static_shadows=125, shadow_contact=250, **shadow_options)),
    (3, dict(static_shadows=125, shadow_contact=50, **shadow_options)),
    (3, dict(sun_step='step', sun_frames_out=sf_step_1, static_shadows=125, shadow_direction_steps=512, soft_shadows=1, **tall_options)),
    (3, dict(sun_step='same', sun_frames_out=sf_still_1, static_shadows=125, shadow_direction_steps=512, soft_shadows=1, **tall_options)),
    (3, dict(sun_step='step', sun_frames_out=sf_step_0, static_shadows=125, shadow_direction_steps=512, soft_shadows=0, **tall_options)),
    (3, dict(sun_step='same', sun_frames_out=sf_still_0, static_shadows=125, shadow_direction_steps=512, soft_shadows=0, **tall_options)),
    (3, dict(sun_step='same', sun_frames_out=sf_steady, static_shadows=125, shadow_direction_steps=512, catalogue_lamps=1, **shadow_options)),
    (3, dict(sun_step='same', sun_frames_out=sf_jumped, static_shadows=125, shadow_direction_steps=512, catalogue_lamps=1, light_history_jump=50, **shadow_options)),
])

assert 'STATICSUN active' not in clear_log and 'STATICSUN active' in shadow_log, shadow_log[-1600:]
assert 'STATICSUN native owned=1 readable=1' in shadow_log, shadow_log[-1600:]
# Lights-gi step 5: the D3D9 lighting buffer is drawn into its own targets and changes no pixel yet. With the directional visibility
# resolved this frame the entry is WorldLightingSoft; both gates off draw nothing.
assert 'WORLDLIGHTING' not in shadow_log and 'WORLDLIGHTING' not in clear_log, shadow_log[-1600:]
# Lights-gi step 8: with Lights on, D3D9's WorldComposite replaces slice 3's apply (no STATICSUN active line, WORLDCOMPOSITE active
# instead); both gates off keep the apply unchanged. The composite is measured against slice 3's output, not required to equal it.
assert 'WORLDLIGHTING entry=WorldLightingSoft sun=1' in lighting_log and 'WORLDCOMPOSITE active' in lighting_log and \
       'STATICSUN active' not in lighting_log, lighting_log[-1600:]
assert 'WORLDCOMPOSITE' not in shadow_log and 'WORLDCOMPOSITE' not in clear_log, shadow_log[-1600:]
diff = [abs(a - b) for ra, rb in zip(lighting_shadowed, shadowed) for pa, pb in zip(ra, rb) for a, b in zip(pa[:3], pb[:3])]
print(f'WorldComposite vs slice 3 shadows (no lamps): max {max(diff)}, mean {sum(diff)/len(diff):.4f}, '
      f'{sum(d > 4 for d in diff)} of {len(diff)} channels differ by more than 4')
# Measured: max 47, mean .055, .27% of channels beyond 4 (the composite's own filtering at depth edges); the bounds leave room.
assert sum(diff)/len(diff) < .2 and sum(d > 4 for d in diff) < len(diff)//100, 'WorldComposite is not close to slice 3'
assert all(pa[3] == pb[3] for ra, rb in zip(lighting_shadowed, shadowed) for pa, pb in zip(ra, rb))
# Lights off, GI on: no local-lighting buffer, so the composite runs on the 1x1 zero texel with CompositeWork.y = 1 and is not black.
assert 'WORLDCOMPOSITE active map=Kalimdor local=0 shadowed=1 gi=1' in gi_log and 'LOCALLIGHTS' not in gi_log, gi_log[-1600:]
gi_luma = sum(sum(px[:3]) for row in gi_shadowed for px in row) / (3 * W * H)
assert gi_luma > 20, gi_luma
print(f'WorldComposite, Lights off and GI on (no local texel): mean channel {gi_luma:.1f}')
check_composite_fog(run_parallel, shadow_options)
# Lights-gi step 6: the light history. Four recordings of the same pose (sun_step='same'): the first has nothing to accept, the next
# three accumulate. The produced light is read by steps 7-8, so the convergence itself is asserted through the accept state log.
# With the directional visibility resolved the distance pass and RemovalSmooth run and TemporalLight leaves its distance unbound.
history_lines = [l for l in history_log.splitlines() if 'LIGHTHISTORY' in l]
assert len(history_lines) == 2 and 'LIGHTHISTORY reset removal=1 distance=normals' in history_lines[0] and \
       'LIGHTHISTORY accepted removal=1 distance=normals' in history_lines[1], history_lines
# A 50-yard camera jump on the fourth frame drops the history (TemporalInfo c57.x = 0).
jump_lines = [l.split('LIGHTHISTORY ')[1].split()[0] for l in jump_log.splitlines() if 'LIGHTHISTORY' in l]
assert jump_lines == ['reset', 'accepted', 'reset'], jump_lines
assert 'STATICSUN active' not in native_log and 'STATICSUN native owned=0 readable=1' in native_log, native_log[-1600:]
print('static sun: client producer on -> Northlight static sun stays off')
assert 'STATICSUN active' not in provider_log, provider_log[-1600:]   # ShadowProvider=0 leaves the client's own shadows
print('static sun: ShadowProvider=0 -> no Northlight static sun')
changed = sum(px[2] < ref[2] - 4 for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
assert 20 < changed < W*H//3, f'static caster changed {changed} pixels'
assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS], 'static sun darkened the sky'
assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
print(f'static sun: {changed} receiver pixels darkened by the cached caster')

# Lights-gi step 16: the lighting buffer (step 5) through the fixture's magnified view (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW=2; 3 shows the
# light history's output). Its values are zero where the sun lights the receiver and non-zero in the cached caster's shadow, so the
# non-zero texels cover the shadowed pixels the apply darkened above and (within the half-resolution filtering) nothing else.
shadow_mask = {(x, y) for y, (row, control) in enumerate(zip(shadowed, clear)) for x, (px, ref) in enumerate(zip(row, control)) if px[2] < ref[2] - 4}
near_mask = {(x + dx, y + dy) for x, y in shadow_mask for dx in range(-3, 4) for dy in range(-3, 4)}
for view, buffer in ((2, buffer_v2), (3, buffer_v3)):
    marked = {(x, y) for y, row in enumerate(buffer) for x, px in enumerate(row) if max(px[:3]) > 8}
    assert shadow_mask <= marked and len(marked - near_mask) < len(shadow_mask) // 4, (view, len(shadow_mask), len(marked), len(marked - near_mask))
assert all(max(px[:3]) <= 8 for row in unlit for px in row), 'the lighting buffer holds light with no shadow'
print(f'lighting buffer: {len(shadow_mask)} shadowed pixels non-zero in the buffer view, none without shadows')

def shadow_darkness_total(frame, baseline):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline) for px, ref in zip(row, control))

# D3D9 shades shadows after its pre-AO copy, so the copy that AO and bloom read holds none.
assert 'STATICSUN active map=Kalimdor strength=125 afterPreAo=1' in order_log, order_log[-1600:]
# Pass timings merge passes by name and list each at its first occurrence. The pre-AO copy and the apply's copy have
# names of their own, so the apply provably comes after the copy that AO and bloom read.
timing = [l for l in order_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1]
names = [part.rsplit(' ', 1)[0].strip() for part in timing.split(': ', 1)[1].split(', ')]
assert names.index('actor sun map') < names.index('pre-ao copy') < names.index('static sun copy') < names.index('static sun resolve') < names.index('ao'), names
assert names.index('static sun map convert') < names.index('static sun visibility') < names.index('static sun resolve'), names
print('static sun: actor map first, AO last')

# The AO composite replaces the colour from a copy, so that copy must hold the shadow or AO erases it.
ao_changed = sum(px[2] < ref[2] - 4 for row, control in zip(ao_shadowed, ao_clear) for px, ref in zip(row, control))
assert ao_changed > changed // 2, f'AO erased the static shadow: {ao_changed} darkened pixels with AO vs {changed} without'
assert 'ao shadowed copy' in names
print(f'static sun with AO: {ao_changed} receiver pixels darkened')

# A missing post-shadow copy must not let AO replace resolved lighting with
# the pre-shadow kernel input. Direct sun bloom still reads that input.
no_lit_copy = {'NORTHLIGHT_TEST_REFUSE_TARGET': 'ao shadowed scene'}
for route, extra in [('direct', {}), ('deferred', {'NORTHLIGHT_TEST_DEFERRED_SUN': '1'})]:
    recovered, recovery_log = run(3, **ao_options, static_shadows=125, catalogue_lamps=int(bool(extra)),
                                  test_env={**no_lit_copy, **extra})
    assert 'STATICSUN active' in recovery_log and 'target ao shadowed scene refused by the test' in recovery_log
    assert recovered == shadowed, f'{route} sun lost after post-shadow copy failure'
    assert 'CONTACTAO path=matched' not in recovery_log
sun_bloom, sun_bloom_log = run(3, **shadow_options, static_shadows=125, bloom=1)
retained, retained_log = run(3, **ao_options, static_shadows=125, bloom=1, test_env=no_lit_copy)
assert 'CONTACTBLOOM active' in sun_bloom_log and 'CONTACTBLOOM active' in retained_log
assert retained == sun_bloom, 'direct sun bloom lost its independent input'

# D3D9's receiver keys: SoftShadows, ShadowStrength, ShadowContactRadius and ShadowSoftness change the image as on D3D9.
assert soft_frame != hard_frame, 'SoftShadows=0 and 1 gave the same penumbra'
assert shadow_darkness_total(hard_frame, clear) > 20, 'the hard filter drew no shadow'
assert shadow_darkness_total(weak_frame, clear) < shadow_darkness_total(shadowed, clear), 'ShadowStrength=20 is not lighter than 125'
assert zero_frame == clear, 'ShadowStrength=0 changed the image'
assert wide_frame != tight_frame, 'ShadowContactRadius did not change the contact band'
print('static sun receiver: SoftShadows, ShadowStrength and ShadowContactRadius change the image')

# A sun direction step crossfades the old and the new occlusion over one second, as D3D9 does (src/world/shadow_transition.h).
def pack_sun_frames(first, extra):
    raw = {'': bytes(c for row in first for px in row for c in px)}
    raw.update(extra)
    return raw

def frame_diff(a, b):
    return sum(abs(a[i] - b[i]) for i in range(0, len(a), 4)), sum(a[i:i + 3] != b[i:i + 3] for i in range(0, len(a), 4))

for soft, step_first, step_extra, step_log, still_first, still_extra, still_log in (
    (1, step_1_first, sf_step_1, step_1_log, still_1_first, sf_still_1, still_1_log),
    (0, step_0_first, sf_step_0, step_0_log, still_0_first, sf_still_0, still_0_log),
):
    stepped = pack_sun_frames(step_first, step_extra)
    still = pack_sun_frames(still_first, still_extra)
    assert step_log.count('STATICSUN fade start cascade=near') == 1, step_log[-1600:]
    assert 'STATICSUN fade start' not in still_log, still_log[-1600:]
    assert len(set(still.values())) == 1, 'a still sun changed the image'
    assert stepped[''] != stepped['.sunend'], f'SoftShadows={soft}: one lattice cell did not move the shadow'
    assert stepped['.sunfade'] != stepped[''] and stepped['.sunfade'] != stepped['.sunend'], f'SoftShadows={soft}: the mid-fade frame equals an endpoint'
    assert stepped['.sunfade'] != stepped['.sunstep'], f'SoftShadows={soft}: the fade did not advance'
    print(f'static sun fade SoftShadows={soft}: shadow pixels vs start {frame_diff(stepped[".sunfade"], stepped[""])[1]}, vs end {frame_diff(stepped[".sunfade"], stepped[".sunend"])[1]}')
print('static sun fade: a direction step crossfades; a still sun does not (SoftShadows=1 and 0)')

# Lights-gi step 16: light-history convergence. With Lights on, four recordings of a still scene give one image (the accepted history
# keeps its light), and a camera jump that drops the history converges to that same image on the next frames.
steady_history = pack_sun_frames(steady_first, sf_steady)
jumped_history = pack_sun_frames(jumped_first, sf_jumped)
assert len(set(steady_history.values()) | set(jumped_history.values())) == 1, 'the light history did not converge to a steady image'
print('light history: a still scene and a dropped history converge to one image')

# Move the wall closer so its shadow covers enough of the fog between the camera and the receiver,
# plus far cascade, terrain reach, near/far blend and cascade cadence on private world caches.
faces = [(0, 1, 2, 0), (0, 2, 3, 0)]
both_sides = faces + [(0, 2, 1, 0), (0, 3, 2, 0)]
near_quad = [(100, 90, 0), (100, 91, 0), (100, 91, 1), (100, 90, 1)]
far_quad = [(-300, 560, 0), (300, 560, 0), (300, 560, 120), (-300, 560, 120)]

fog_sun_layer, fog_sun_cache = private_layer('sun-fog')
write_world_geometry([(12, -4, 0), (12, 4, 0), (12, 4, 12), (12, -4, 12)], faces, cache_root=fog_sun_cache)
fog_shadow_options = dict(shadow_options, directory=fog_sun_layer, haze_scene='static-sun-fog', static_shadows=125,
                          worldfog=1, fogterrain=0, fognoise=0, static_shadow_far=0)

far_sun_layer, far_sun_cache = private_layer('sun-far')
write_world_geometry([(138, -20, 0), (138, 20, 0), (138, 20, 28), (138, -20, 28)], faces, cutout=True, cache_root=far_sun_cache)
far_options = dict(shadow_options, directory=far_sun_layer, haze_scene='static-sun-far')

# Cutouts on two disjoint visible pages, including a partial final page.
# Removing their neighbours must not change the vertex or material identity.
paged_layer, paged_cache = private_layer('sun-pages')
wall = [(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)]
outer = [(100, 145, 0), (100, 146, 0), (100, 146, 1), (100, 145, 1)]
hidden = [(4, 5, 6, 0), (4, 6, 7, 0)] * 64
triangles = hidden + [faces[0]] * 128 + hidden + [faces[1]]
write_world_geometry(wall + outer, triangles, cutout=True, cache_root=paged_cache)
paged_options = dict(shadow_options, directory=paged_layer, static_shadow_far=0, static_shadows=125)
full_map, _ = run(3, **paged_options, test_env={'NORTHLIGHT_TEST_FULL_SUN': '1'})
page_map, page_log = run(3, **paged_options)
unshadowed, _ = run(3, **dict(paged_options, static_shadows=0))
assert 'STATICSUN pages total=385 submitted=129' in page_log, page_log[-1600:]
assert full_map == page_map and page_map != unshadowed, 'paged cutout differs or has no effect'
empty_layer, empty_cache = private_layer('sun-empty-pages')
write_world_geometry(outer, faces * 128, cache_root=empty_cache)
empty_map, empty_log = run(3, **dict(paged_options, directory=empty_layer))
assert 'STATICSUN pages total=256 submitted=0' in empty_log, empty_log[-1600:]
assert empty_map == unshadowed, 'the clear must survive a fully rejected draw'

terrain_model_layer, terrain_model_cache = private_layer('sun-terrain-model')
write_world_geometry(near_quad, faces, cache_root=terrain_model_cache)
write_world_geometry(far_quad, both_sides, tile='30_32', category=2, scene_hash='1' * 64, cache_root=terrain_model_cache)
terrain_cat0_layer, terrain_cat0_cache = private_layer('sun-terrain-cat0')
write_world_geometry(near_quad, faces, cache_root=terrain_cat0_cache)
write_world_geometry(far_quad, both_sides, tile='30_32', category=0, scene_hash='1' * 64, cache_root=terrain_cat0_cache)
terrain_none_layer, terrain_none_cache = private_layer('sun-terrain-none')
write_world_geometry(near_quad, faces, cache_root=terrain_none_cache)
low_sun = dict(shadow_options, haze_scene='static-sun-far', sun_direction='-.2,.96,.2')

blend_layer, blend_cache = private_layer('sun-blend')
write_world_geometry([(31, -4.3, -2.2), (31, 4.3, -2.2), (31, 4.3, 10.8), (31, -4.3, 10.8)],
                     faces, untextured_cutoff=.5, cache_root=blend_cache)
blend_options = dict(shadow_options, directory=blend_layer, haze_scene='static-sun-blend')

((clear_fog, clear_fog_log), (shadow_fog, shadow_fog_log),
 (far_clear, _), (near_only, near_log), (with_far, far_log),
 (terrain_clear, _), (as_model, model_log), (as_terrain, terrain_log), (no_terrain, missing_log),
 (blend_clear, _), (blend_near, _), (blend_far, _), (_, cadence_log), (steps_frame, _), (fine_frame, _)) = run_parallel([
    (3, dict(godrays=0, **fog_shadow_options)),
    (3, dict(godrays=1, **fog_shadow_options)),
    (3, dict(static_shadows=0, **far_options)),
    (3, dict(static_shadows=125, static_shadow_far=0, **far_options)),
    (3, dict(static_shadows=125, **far_options)),
    (3, dict(low_sun, static_shadows=0, directory=terrain_model_layer)),
    (3, dict(low_sun, static_shadows=125, directory=terrain_model_layer)),
    (3, dict(low_sun, static_shadows=125, directory=terrain_cat0_layer)),
    (3, dict(low_sun, static_shadows=125, directory=terrain_none_layer)),
    (3, dict(static_shadows=0, **blend_options)),
    (3, dict(static_shadows=125, static_shadow_far=0, **blend_options)),
    (3, dict(static_shadows=125, **blend_options)),
    (3, dict(static_shadows=125, far_shadow_interval=4, near_shadow_interval=1, shadow_direction_steps=256, **blend_options)),
    (3, dict(static_shadows=125, shadow_direction_steps=256, **blend_options)),
    (3, dict(static_shadows=125, shadow_direction_steps=2048, **blend_options)),
])

assert all('STATICSUN active' in log for log in (clear_fog_log, shadow_fog_log))
assert 'WORLDFOG static sun shadows active' not in clear_fog_log
assert 'WORLDFOG static sun shadows active' in shadow_fog_log
changed_fog = sum(max(ref[i] - px[i] for i in range(3)) >= 2
                  for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
assert changed_fog > 20, f'static shadows did not change imported scattering ({changed_fog} pixels)'
assert all(px[3] == ref[3] for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
print(f'static sun fog: {changed_fog} pixels darkened by shadowing the medium')

assert near_only == far_clear and 'STATICSUN far active' not in near_log
assert 'STATICSUN far active' in far_log, far_log[-1500:]
def shadow_darkness(frame, baseline, start=0, end=W):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline)
               for px, ref in zip(row[start:end], control[start:end]))

assert shadow_darkness(with_far, far_clear, W//2) > 400, 'far caster did not shade the opaque half'
assert shadow_darkness(with_far, far_clear, 0, W//2-2) < 30, 'far alpha cutout shaded the clear half'
assert with_far[:SKY_ROWS] == far_clear[:SKY_ROWS], 'far cascade darkened the sky'
assert all(px[3] == ref[3] for row, control in zip(with_far, far_clear) for px, ref in zip(row, control))

assert 'STATICSUN terrain cache ready' in terrain_log and 'SHADOWRANGE map=Kalimdor zone=0 reach=1120' in terrain_log, terrain_log[-1500:]
assert shadow_darkness(as_model, terrain_clear) < 100, 'a model beyond the far crop cast a shadow'
assert shadow_darkness(as_terrain, terrain_clear) > 400, 'terrain beyond the far crop did not shade the receiver'
assert 'STATICSUN terrain cache refused' in missing_log and shadow_darkness(no_terrain, terrain_clear) < 100, missing_log[-1500:]
print(f'static sun terrain reach: terrain beyond the far crop shades ({shadow_darkness(as_terrain, terrain_clear)}), a model does not')

near_darkness = shadow_darkness(blend_near, blend_clear)
blended_darkness = shadow_darkness(blend_far, blend_clear)
assert near_darkness > 400 and blended_darkness >= near_darkness * .98, (near_darkness, blended_darkness)
print(f'static sun far: cutout coverage and near/far overlap passed ({near_darkness}, {blended_darkness})')

assert 'STATICSUN cascade near action=R reason=invalid interval=1' in cadence_log, cadence_log[-1600:]
assert 'STATICSUN cascade far action=R reason=invalid interval=4' in cadence_log, cadence_log[-1600:]
print(f'static sun cascades: cadence logged; coarse vs fine direction lattice differ in {sum(a != b for ra, rb in zip(steps_frame, fine_frame) for a, b in zip(ra, rb))} pixels')

# The receiver is behind the model. The static caster in the separate cache
# lies farther from the sun and cannot shade the receiver.
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)], faces)
actor_options = dict(shadow_options, haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0)
rigid_options = dict(actor_options, haze_scene='static-sun-actor-rigid')
actor_far_layer, actor_far_cache = private_layer('actor-far')
write_world_geometry([(150, -1, 60), (150, 1, 60), (150, 1, 62), (150, -1, 62)], faces, cache_root=actor_far_cache)
far_scene = dict(shadow_options, directory=actor_far_layer, haze_scene='static-sun-actor-far', static_shadows=125,
                 actor_distance=100, sun_direction='-.8,0,.6')
indirect_detail_options = dict(actor_options, haze_scene='static-sun-actor-indirect-indexed')
culled_detail_options = dict(actor_options, haze_scene='static-sun-actor-indirect-culled')
ind_idx_opt = dict(actor_options, haze_scene='static-sun-actor-indirect-indexed')
ind_idx_rej = dict(ind_idx_opt, haze_scene='static-sun-actor-indirect-indexed-rejected')
ind_non_opt = dict(actor_options, haze_scene='static-sun-actor-indirect-nonindexed')
ind_non_rej = dict(ind_non_opt, haze_scene='static-sun-actor-indirect-nonindexed-rejected')

((actor_clear, _), (shadowed, actor_log), (rigid, rigid_log),
 (floor_frame, floor_log), (kept_frame, kept_log), (open_frame, open_log), (rigid_floor, rigid_floor_log),
 (coarse_frame, coarse_log), (near_frame, near_log), (fine_frame, fine_log),
 (edge_hard, edge_hard_log), (edge_zero, edge_zero_log), (edge_25, edge_25_log), (edge_100, edge_100_log),
 (far_off, _), (far_on, far_actor_log), (near_off, _), (near_on, _),
 (indirect_coarse, indirect_coarse_log), (indirect_outside, indirect_outside_log),
 (indirect_fine, indirect_fine_log), (indirect_clear, _),
 (culled_coarse, culled_coarse_log), (culled_outside, culled_outside_log),
 (culled_fine, culled_fine_log), (culled_clear, _),
 (culled_fine_back, _), (culled_fine_front, _),
 (ind_idx_shad, ind_idx_log), (ind_idx_r_on, _), (ind_idx_r_off, _),
 (ind_non_clear, _), (ind_non_shad, ind_non_log), (ind_non_r_on, _), (ind_non_r_off, _)) = run_parallel([
    (3, dict(actor_shadows=0, **actor_options)),
    (3, dict(actor_shadows=1, **actor_options)),
    (3, dict(actor_shadows=1, **rigid_options)),
    (3, dict(actor_shadows=1, min_skinned=500, **actor_options)),
    (3, dict(actor_shadows=1, min_skinned=1, actor_radius=40, actor_budget=16, actor_cpu=3, **actor_options)),
    (3, dict(actor_shadows=1, actor_radius=0, **actor_options)),
    (3, dict(actor_shadows=1, min_skinned=500, **rigid_options)),
    (3, dict(actor_shadows=1, actor_detail=0, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, soft_shadows=0, shadow_softness=100, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, soft_shadows=1, shadow_softness=0, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, soft_shadows=1, shadow_softness=25, **actor_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, soft_shadows=1, shadow_softness=100, **actor_options)),
    (3, dict(actor_shadows=0, **far_scene)),
    (3, dict(actor_shadows=1, **far_scene)),
    (3, dict(actor_shadows=0, **dict(far_scene, static_shadow_far=0))),
    (3, dict(actor_shadows=1, **dict(far_scene, static_shadow_far=0))),
    (3, dict(actor_shadows=1, actor_detail=0, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=0, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=0, **culled_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, **culled_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, **culled_detail_options)),
    (3, dict(actor_shadows=0, **culled_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, test_env={'NORTHLIGHT_TEST_ACTOR_CULL': 'back'}, **culled_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, test_env={'NORTHLIGHT_TEST_ACTOR_CULL': 'front'}, **culled_detail_options)),
    (3, dict(actor_shadows=1, **ind_idx_opt)),
    (3, dict(actor_shadows=1, **ind_idx_rej)),
    (3, dict(actor_shadows=0, **ind_idx_rej)),
    (3, dict(actor_shadows=0, **ind_non_opt)),
    (3, dict(actor_shadows=1, **ind_non_opt)),
    (3, dict(actor_shadows=1, **ind_non_rej)),
    (3, dict(actor_shadows=0, **ind_non_rej)),
])

assert 'STATICSUN actors active' in actor_log and 'STATICSUN actors active' in rigid_log, rigid_log[-1600:]
assert shadow_darkness(shadowed, actor_clear) > 400 and shadow_darkness(rigid, actor_clear) > 400, 'a direct actor did not cast its world shadow'
assert rigid == shadowed, 'a rigid pipeline cast a different shadow from the skinned one'
assert shadowed[:SKY_ROWS] == actor_clear[:SKY_ROWS]
assert all(px[3] == ref[3] for row, control in zip(shadowed, actor_clear) for px, ref in zip(row, control))
print('actor sun map: skinned and rigid direct draws cast the same shadow')

assert floor_frame == actor_clear and 'ACTORSHADOW selected=0' in floor_log, floor_log[-1600:]
assert kept_frame == shadowed and 'ACTORSHADOW selected=1 radius=40 level=0' in kept_log, kept_log[-1600:]
assert open_frame == shadowed and 'ACTORSHADOW selected=1 radius=0 level=0' in open_log, open_log[-1600:]
assert rigid_floor == shadowed and 'ACTORSHADOW selected=1' in rigid_floor_log, rigid_floor_log[-1600:]
print('actor selection: the triangle floor removes the actor; radius, budget and CPU budget keep a lone actor; rigid is exempt')

assert near_frame == coarse_frame, 'an actor outside the detail map left the near cascade'
assert 'ACTORSHADOW detail map inside=0' not in fine_log and 'ACTORSHADOW detail map' in fine_log and 'ACTORSHADOW detail map' not in coarse_log, fine_log[-1600:]
assert shadow_darkness(coarse_frame, actor_clear) > 400 and shadow_darkness(fine_frame, actor_clear) > 400, 'an actor detail setting lost the shadow'
assert coarse_frame != fine_frame, 'ActorShadowDetail 0 and 1 gave the same actor shadow edges'
def shadow_pixels(frame):
    dark = [max(0, ref[2] - px[2]) for row, control in zip(frame, actor_clear) for px, ref in zip(row, control)]
    limit = max(dark) * .1
    return sum(1 for v in dark if v > limit)
assert shadow_pixels(fine_frame) < shadow_pixels(coarse_frame) * 1.1, (shadow_pixels(fine_frame), shadow_pixels(coarse_frame))
print(f'actor detail map: detail 0 and 1 differ in {sum(a != b for ra, rb in zip(coarse_frame, fine_frame) for a, b in zip(ra, rb))} pixels')

for frame, log in ((edge_hard, edge_hard_log), (edge_zero, edge_zero_log), (edge_25, edge_25_log), (edge_100, edge_100_log)):
    assert 'ACTORSHADOW detail map inside=1' in log
    assert shadow_darkness(frame, actor_clear) > 400
assert edge_zero == edge_hard, 'zero softness changed the uniform actor shadow'
def changed_actor_pixels(frame):
    return sum(a != b for row, control in zip(frame, edge_hard) for a, b in zip(row, control))
mid_changes = changed_actor_pixels(edge_25)
wide_changes = changed_actor_pixels(edge_100)
assert 0 < mid_changes < wide_changes, (mid_changes, wide_changes)
print(f'actor PCSS: zero matches uniform, changed pixels at 25 and 100 are {mid_changes} and {wide_changes}')

assert 'actor far map' in far_actor_log, far_actor_log[-1600:]
assert shadow_darkness(far_on, far_off) > 400, 'an actor beyond the near cascade did not cast on a far receiver'
assert shadow_darkness(near_on, near_off) == 0, 'the near cascade shaded an actor that lies beyond it'
print(f'actor far cascade: shadow {shadow_darkness(far_on, far_off)} on the far wall with the far map, {shadow_darkness(near_on, near_off)} without')

assert 'ACTORSHADOW detail map' in indirect_fine_log and 'split=1' in indirect_fine_log, indirect_fine_log[-1600:]
assert shadow_darkness(indirect_coarse, indirect_clear) > 400 and shadow_darkness(indirect_fine, indirect_clear) > 400, 'a split indirect actor lost its shadow'
assert indirect_fine != indirect_coarse, 'the detail map did not change the indirect actor shadow'
assert indirect_outside == indirect_coarse, 'an indirect actor outside the detail map left the near cascade'
print('indirect actor detail map: sub-draws split between the near cascade and the detail map')

assert 'ACTORSHADOW detail map' in culled_fine_log and 'ACTORSHADOW detail map inside=0' not in culled_fine_log, culled_fine_log[-1600:]
assert shadow_darkness(culled_coarse, culled_clear) > 400 and shadow_darkness(culled_fine, culled_clear) > 400, 'a GPU-culled indirect actor lost its shadow'
assert culled_fine != culled_coarse, 'the detail map did not change the GPU-culled indirect actor shadow'
assert culled_outside == culled_coarse, 'a GPU-culled indirect actor outside the detail map left the near cascade'
assert shadow_darkness(culled_fine_back, culled_clear) > 400 and shadow_darkness(culled_fine_front, culled_clear) > 400, (
    'face culling dropped a single-sided actor draw from the detail shadow map',
    shadow_darkness(culled_fine_back, culled_clear), shadow_darkness(culled_fine_front, culled_clear))
print('culled indirect actor detail map: GPU-culled draws split between the near cascade and the detail map')

# Keep the root inside the detail map for both the failure and its near-only reference.
detail_cases = [('direct', actor_options, coarse_frame, fine_frame),
                ('indexed', indirect_detail_options, indirect_coarse, indirect_fine),
                ('culled', culled_detail_options, culled_coarse, culled_fine)]
detail_recovery = run_parallel([
    (3, dict(options, actor_shadows=1, actor_in_detail=1, actor_detail=detail,
             test_env={'NORTHLIGHT_TEST_REFUSE_TARGET': 'actor detail map'} if detail else {}))
    for _, options, _, _ in detail_cases for detail in (0, 1)
])
lost = []
for index, (kind, _, coarse, fine) in enumerate(detail_cases):
    (reference, _), (fallback, log) = detail_recovery[2*index:2*index+2]
    assert 'EFFECTHOST target actor detail map refused by the test' in log, log[-1600:]
    assert 'ACTORSHADOW detail map' not in log, log[-1600:]
    assert reference == coarse and reference != fine, f'{kind} detail control did not isolate the map'
    if fallback != reference:
        lost.append(kind)
assert not lost, f'actor detail allocation failure changed the near shadow for {lost}'
print('Actor detail allocation failure kept the exact near shadow for direct, indexed and GPU-culled casters.')

indirect_actor_sun = []
for indirect_kind, ind_clear, ind_shad, ind_log, ind_rej, ind_rej_ref in (
    ('indexed', indirect_clear, ind_idx_shad, ind_idx_log, ind_idx_r_on, ind_idx_r_off),
    ('nonindexed', ind_non_clear, ind_non_shad, ind_non_log, ind_non_r_on, ind_non_r_off),
):
    darkness = shadow_darkness(ind_shad, ind_clear)
    assert 'STATICSUN actor indirect replay batches=1' in ind_log, ind_log[-1600:]
    assert darkness > 400, f'{indirect_kind} actor did not cast a shadow'
    assert ind_rej == ind_rej_ref, f'{indirect_kind} foreign projection or zero valid count cast a shadow'
    assert ind_shad[:SKY_ROWS] == ind_clear[:SKY_ROWS]
    assert all(px[3] == ref[3] for row, control in zip(ind_shad, ind_clear) for px, ref in zip(row, control))
    indirect_actor_sun.append((ind_shad, darkness))
assert indirect_actor_sun[0] == indirect_actor_sun[1]
print(f'actor sun map: indexed-count and non-indexed GPU indirect casters passed ({darkness} levels)')

# One authored catalogue record lights the opaque plane. The second record is a
# kind 2 model emitter, which D3D9 parity now admits too (count=2).
catalogue = out / 'world-cache/lights/Kalimdor.fgl'
catalogue.parent.mkdir(parents=True, exist_ok=True)
catalogue.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 2) +
                      struct.pack('<8fQII', 24, 0, -4, .8, .2, .08, 1, 9, 1, 3, 0) +
                      struct.pack('<8fQII', 24, -12, -4, 0, 0, 1, 1, 9, 2, 2, 0))
lamp_options = dict(directory=fixture_dir, haze_scene='catalogue-lamps', ao_strength=0, haze=0, static_shadows=0)
# Overlapping lamps on the dark receiver must accumulate above white before
# the fixed -2 EV readback. A clamped intermediate cannot exceed code 64.
hdr_layer, hdr_cache = private_layer('hdr-lamp')
(hdr_cache / 'lights').mkdir(parents=True, exist_ok=True)
(hdr_cache / 'lights/Kalimdor.fgl').write_bytes(
    b'FGL1' + struct.pack('<3I', 2, 48, 3) +
    b''.join(struct.pack('<8fQII', 24, y, -4, 24, .2, .08, 1, 9, i, 3, 0)
             for i, y in enumerate((-1, 0, 1), 1)))
(hdr_layer.parent / 'northlight-renderer.ini').write_text(
    '[Renderer]\nHDRPipelineVersion=2\nExperimentalHDR=1\nHDRExposureMode=Manual\nHDRExposure=-2\n'
    'HDRBloomStrength=0\nHDRPaperWhite=80\nHDRLegacyExpansion=0\n', encoding='ascii')
hdr_cases = dict(lamp_options, directory=hdr_layer,
                 test_env={'NORTHLIGHT_VKLAYER_EVIDENCE': '0', 'NORTHLIGHT_TEST_HDR_LIGHTING': '1'})
hdr_base, base_log = run(3, catalogue_lamps=0, **hdr_cases)
hdr_lit, hdr_log = run(3, catalogue_lamps=1, **hdr_cases)
assert 'HDR fixture linearLighting=0 output=1' in base_log, base_log[-1200:]
assert 'HDR fixture linearLighting=1 output=1' in hdr_log, hdr_log[-1200:]
assert 'LOCALLIGHTS active map=Kalimdor count=3 ' in hdr_log, hdr_log[-1200:]
assert hdr_lit[:SKY_ROWS] == hdr_base[:SKY_ROWS]
assert all(a[3] == b[3] for row, control in zip(hdr_lit, hdr_base) for a, b in zip(row, control))
assert max(max(p[:3]) for row in hdr_base for p in row) <= 65
hdr_pixels = sum(r > 70 and r > max(b, g) for row in hdr_lit for b, g, r, _ in row)
assert 20 < hdr_pixels < W*H//3, hdr_pixels
print(f'Vulkan HDR local light above reference white on {hdr_pixels} receiver pixels')
# A hot additive quad on a black receiver has no red albedo to relight.
# Holding it over the lamp must leave the recovered flame and alpha intact.
torch_cases = dict(hdr_cases, quads=True, test_env=dict(
    hdr_cases['test_env'], NORTHLIGHT_TEST_FOG_EFFECT='torch', NORTHLIGHT_TEST_HDR_TORCH='1'))
torch_only, _ = run(3, catalogue_lamps=0, **torch_cases)
torch_lit, torch_log = run(3, catalogue_lamps=1, **torch_cases)
assert 'HDR fixture linearLighting=1 output=1' in torch_log, torch_log[-1200:]
flame = [(a, b) for first, second in zip(torch_only[SKY_ROWS:], torch_lit[SKY_ROWS:])
         for a, b in zip(first[:W//2-1], second[:W//2-1]) if a[2] > 100]
assert len(flame) > W * H // 5, len(flame)
assert all(a[3] == b[3] for a, b in flame)
assert max(abs(a[2] - b[2]) for a, b in flame) <= 2, max(abs(a[2] - b[2]) for a, b in flame)

# Same draw and same 8-bit back buffer. Only a recognised shader pair can
# recover the native 1.7 red channel before tone mapping at -2 EV.
native_shaders = manifest_shaders('hdr-native', original +
    b'record 00001111222233334444555566667777 pixel ps_3_0 quad.frag.spv\nname Combiners_Mod:0\n')
native_options = dict(hdr_cases, test_env=dict(hdr_cases['test_env'], NORTHLIGHT_TEST_HDR_OPAQUE='1'))
clipped, _ = run(3, catalogue_lamps=0, **native_options)
native, native_log = run(3, catalogue_lamps=0, shaders_dir=native_shaders, **native_options)
assert 'HDR opaque replay draws=' in native_log, native_log[-2000:]
assert max(p[2] for row in clipped for p in row) <= 65
assert all(a[3] == b[3] for row, control in zip(native, clipped) for a, b in zip(row, control))
over_white = sum(a[2] > 160 and b[2] <= 65 for row, control in zip(native, clipped) for a,b in zip(row, control))
assert 0 < over_white < W*H//8, (over_white, max(p[2] for row in native for p in row))
print(f'Vulkan native HDR recovered {over_white} over-white pixels with legacy expansion and lamps off')
# The matched AO composite used to saturate every pixel, including identity
# visibility. Keep the recovered source above diffuse white through AO.
occluded, ao_log = run(3, catalogue_lamps=0, shaders_dir=native_shaders,
                       **dict(native_options, ao_strength=100, ao_method=3, ao_quality=1))
assert 'CONTACTAO path=matched method=3 quality=1' in ao_log, ao_log[-1200:]
assert sum(p[2] > 160 for row in occluded for p in row) >= over_white//2
assert all(a[3] == b[3] for row, control in zip(native, occluded) for a,b in zip(row,control))
# Match the bytecode and the declared stock family independently. Labelling
# an unlit program as lit (or vice versa) must leave its 8-bit result intact.
for material, perm in (('material', 1), ('self', 0)):
    variants = []
    for declared in (1-perm, perm):
        record = original.replace(b'name Diffuse_T1:0', f'name Diffuse_T1:{declared}'.encode('ascii'))
        folder = manifest_shaders(f'hdr-{material}-{declared}', record +
            b'record 00001111222233334444555566667779 vertex vs_3_0 hdr-cover.vert.spv\nname Diffuse_T1:0\n'
            b'record 00001111222233334444555566667778 pixel ps_3_0 hdr-surface.frag.spv\nname Combiners_Mod:0\n')
        copy2(folder / f'hdr-{material}.vert.spv', folder / 'model.vert.spv')
        options = dict(hdr_cases, test_env=dict(hdr_cases['test_env'], NORTHLIGHT_TEST_HDR_MATERIAL='1'))
        image, log = run(3, catalogue_lamps=0, shaders_dir=folder, **options)
        assert ('HDR material replay draws=' in log) == (perm == declared), (material, declared, log[-1600:])
        variants.append(image)
        if material == 'self' and perm == declared:
            strict = dict(options, test_env=dict(options['test_env'], NORTHLIGHT_TEST_HDR_STRICT_LESS='1'))
            bounded, strict_log = run(3, catalogue_lamps=0, shaders_dir=folder, **strict)
            assert 'HDR material replay draws=' not in strict_log
            assert max(p[2] for row in bounded for p in row) <= 65
            options['test_env']['NORTHLIGHT_TEST_HDR_COVER'] = '1'
            covered, covered_log = run(3, catalogue_lamps=0, shaders_dir=folder, **options)
            assert 'HDR material replay draws=' in covered_log and max(p[2] for row in covered for p in row) <= 65
    stock, restored = variants
    hot = sum(b[2] > 100 and a[2] <= 65 for x, y in zip(stock, restored) for a, b in zip(x, y))
    assert 0 < hot < W*H//8, (material, hot, max(p[2] for row in restored for p in row))
    errors = [(a, b) for x, y in zip(stock, restored) for a, b in zip(x, y)
              if a[3] != b[3] or max(abs(a[c]-b[c]) for c in (0, 1)) > 1]
    assert not errors, (material, len(errors), errors[:5])
    print(f'Vulkan {material} recovered {hot} HDR pixels with unchanged alpha and unlit channels')
ao_lamp_options = dict(lamp_options, ao_strength=100)
no_token = dict(LocalLights=1, LocalLightLimit=64, EquipmentLights=1, AttachedLightShadows=1, AttachedShadowInner=50, PointShadows=1,
                PointShadowLimit=4, PointShadowDistance=48, PointShadowRefreshMs=0, PointShadowFacesPerFrame=1,
                PointShadowAdaptiveRefresh=1, ShadowRefreshCpuMs=2, GI=1, GIStrength=100, GIBrightness=100, GIChunkRadius=1,
                GIDistance=36, GIDynamicProbes=1, GIPrelitMix=50, GIPreserveRigidRoomLight=1, GIProbeAhead=1, GIProbeMoveStep=1,
                GIThreads=2, GIRays=64, GIBounces=2, GIFastBVH=1)
flash_layer, flash_cache = private_layer('lamp-flash')
(flash_cache / 'lights').mkdir(parents=True, exist_ok=True)
(flash_cache / 'lights/Kalimdor.fgl').write_bytes(
    b'FGL1' + struct.pack('<3I', 2, 48, 1) + struct.pack('<8fQII', 24, 0, -4, .8, .8, .2, 1, 9, (0xfed << 52) | 1, 2, 32))
fog_options = dict(lamp_options, worldfog=1, fognoise=0, catalogue_lamps=0, haze_scene='catalogue-fog')
regional_fog_options = dict(fog_options, worldfog=0, regionalfog=1, haze_scene='catalogue-fog-regional')
missing_fog = dict(fog_options, haze_scene='catalogue-fog-no-terrain')
def shader_hash(name):
    value = 14695981039346656037
    for byte in (shaders/name).read_bytes():
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return f'{value:016x}'
equipment_options = dict(fog_options, equipment_fog_hash=shader_hash('model.vert.spv'))
# These frames are compared pixel by pixel, so a slow frame must not change how far the light has faded in.
equipment_lamp_options = dict(lamp_options, equipment_fog_hash=shader_hash('model.vert.spv'), extra_frames=12, fixed_clock=1)
# The client records the world straight into the primary when little is visible.
two_lights = {'NORTHLIGHT_TEST_EQUIPMENT_LIGHTS': '2'}   # the model shader reads two point lights
inline_world = dict(reuse_world='submitted', test_env={'NORTHLIGHT_TEST_WORLD_DIRECT': '1'})
def carried_light_edit(name, override):
    """A settings folder whose light emitter overrides edit the fixture's carried light."""
    root = out / 'carried-light' / name
    root.mkdir(parents=True, exist_ok=True)
    (root / 'northlight-light-overrides.json').write_text(
        json.dumps({'version': 1, 'types': {'carried:ff401a:0.5,0.7,0.03': override}, 'instances': {}}), encoding='ascii')
    return root

((plain, plain_log), (clear, clear_log), (lit, lamp_log), (final, final_log), (final_one, _),
 (ao_plain, _), (ao_final, ao_final_log), (one, one_log), (no_token_frame, no_token_log), (flash_frame, flash_log),
 (imp_clear, _), (imp_glow, imp_log), (reg_clear, _), (reg_glow, reg_log),
 (miss_clear, _), (miss_glow, miss_log), (quad_clear, _), (quad_glow, quad_log),
 (eqf_clear, _), (eqf_light, eqf_log),
 (eqf_inv_c, _), (eqf_inv_d, eqf_inv_log), (eqf_unx_c, _), (eqf_unx_d, eqf_unx_log),
 (eqf_dup_c, _), (eqf_dup_d, eqf_dup_log),
 (eq_off, eq_off_log), (eq_on, eq_log),
 (inv_clear, _), (inv_dark, inv_log), (unex_clear, _), (unex_dark, unex_log),
 (eq_inline_off, _), (eq_inline_on, eq_inline_log), (eqf_inline_off, _), (eqf_inline_on, eqf_inline_log),
 (eq_second_off, _), (eq_second_on, eq_second_log), (eq_second_one, eq_second_one_log),
 (_, eq_ind_log), (current_lit, eq_cull_log), (old_clear, _), (old_lit, old_log), (short_clear, _), (short_lit, short_log),
 (eq_edit_dark, _), (eq_edit_near, _), (eqf_edit_dark, _)) = run_parallel([
    (3, dict(catalogue_lamps=0, **lamp_options)),
    (3, dict(catalogue_lamps=0, local_lighting_view=1, **lamp_options)),
    (3, dict(catalogue_lamps=1, local_lighting_view=1, **lamp_options)),
    (3, dict(catalogue_lamps=1, **lamp_options)),
    (3, dict(catalogue_lamps=1, catalogue_lamp_limit=1, **lamp_options)),
    (3, dict(catalogue_lamps=0, **ao_lamp_options)),
    (3, dict(catalogue_lamps=1, **ao_lamp_options)),
    (3, dict(catalogue_lamps=1, catalogue_lamp_limit=1, local_lighting_view=1, **lamp_options)),
    (3, dict(quality=no_token, **lamp_options)),
    (3, dict(catalogue_lamps=1, local_lighting_view=1, **dict(lamp_options, directory=flash_layer))),
    (3, dict(catalogue_fog=0, **fog_options)),
    (3, dict(catalogue_fog=1, **fog_options)),
    (3, dict(catalogue_fog=0, **regional_fog_options)),
    (3, dict(catalogue_fog=1, **regional_fog_options)),
    (3, dict(catalogue_fog=0, **missing_fog)),
    (3, dict(catalogue_fog=1, **missing_fog)),
    (3, dict(quads=True, catalogue_fog=0, **fog_options)),
    (3, dict(quads=True, catalogue_fog=1, **fog_options)),
    (3, dict(equipment_fog=0, equipment_fog_bank='valid', **equipment_options)),
    (3, dict(equipment_fog=1, equipment_fog_trace=1, equipment_fog_bank='valid', **equipment_options)),
    (3, dict(equipment_fog=0, equipment_fog_bank='invalid', **equipment_options)),
    (3, dict(equipment_fog=1, equipment_fog_bank='invalid', **equipment_options)),
    (3, dict(equipment_fog=0, equipment_fog_bank='unexecuted', **equipment_options)),
    (3, dict(equipment_fog=1, equipment_fog_bank='unexecuted', **equipment_options)),
    (3, dict(catalogue_fog=1, equipment_fog=0, equipment_fog_bank='duplicate', **equipment_options)),
    (3, dict(catalogue_fog=1, equipment_fog=1, equipment_fog_bank='duplicate', **equipment_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='valid', **inline_world, **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid', **inline_world, **equipment_lamp_options)),
    (3, dict(equipment_fog=0, equipment_fog_bank='valid', **inline_world, **equipment_options)),
    (3, dict(equipment_fog=1, equipment_fog_bank='valid', **inline_world, **equipment_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='second', test_env=two_lights, **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='second', test_env=two_lights, **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='second', **equipment_lamp_options)),
    *[(3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='indirect',
               **dict(equipment_lamp_options, haze_scene=f'static-sun-actor-indirect-{kind}',
                      equipment_fog_hash=shader_hash('actor-shadow.vert.spv'))))
      for kind in ('indexed', 'culled')],
    # Only the first (empty) item belongs to this frame. The next still references a torch.
    *[(3, dict(catalogue_lamps=1, equipment_lights=enabled, equipment_fog_bank='indirect',
               test_env={knob: '1'},
               **dict(equipment_lamp_options, haze_scene='static-sun-actor-indirect-culled',
                      equipment_fog_hash=shader_hash('actor-shadow.vert.spv'))))
      for knob in ('NORTHLIGHT_TEST_OLD_TORCH', 'NORTHLIGHT_TEST_SHORT_TORCH_OUTPUT') for enabled in (0, 1)],
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid',
             settings_root=carried_light_edit('dark', {'intensity': 0}), **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid',
             settings_root=carried_light_edit('near', {'distance': 8}), **equipment_lamp_options)),
    (3, dict(equipment_fog=1, equipment_fog_bank='valid',
             settings_root=carried_light_edit('fog-dark', {'intensity': 0}), **equipment_options)),
])

assert 'LOCALLIGHTS' not in clear_log and clear == plain, 'a gate that is off produced a local-lighting buffer'
assert 'LOCALLIGHTS active map=Kalimdor count=2 batches=1 ' in lamp_log, lamp_log[-1500:]
assert 'WORLDLIGHTING' not in clear_log and 'WORLDLIGHTING entry=WorldLightingUnshadowed sun=0' in lamp_log, lamp_log[-1500:]
assert 'LIGHTHISTORY reset removal=0 distance=temporal' in lamp_log, lamp_log[-1500:]
red_lit = sum(px[2] > 4 for row in lit for px in row)
blue_lit = sum(px[0] > 4 for row in lit for px in row)
assert red_lit > 20 and blue_lit > 20 and red_lit + blue_lit < W*H//3, (red_lit, blue_lit)
assert all(px[:3] == (0, 0, 0) for row in lit[:SKY_ROWS] for px in row), 'catalogue lamp lit the sky'
lit_x = [x for row in lit for x, px in enumerate(row) if px[:3] != (0, 0, 0)]
assert min(lit_x) >= 40 and max(lit_x) < 220, (min(lit_x), max(lit_x))
assert all(x < W//2 for row in lit for x, px in enumerate(row) if px[0] > 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row in lit for x, px in enumerate(row) if px[2] > 4), 'red light beyond its lamp'
assert 'WORLDCOMPOSITE active map=Kalimdor local=1 ' in final_log and 'STATICSUN active' not in final_log, final_log[-1500:]
final_red = sum(px[2] > ref[2] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
final_blue = sum(px[0] > ref[0] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps: final image red {final_red} and blue {final_blue} pixels lit (buffer: {red_lit}, {blue_lit})')
assert final_red > 20 and final_blue > 20 and final_red + final_blue < W*H//3, (final_red, final_blue)
assert final[:SKY_ROWS] == plain[:SKY_ROWS], 'catalogue lamp lit the sky'
assert all(px[3] == ref[3] for row, control in zip(final, plain) for px, ref in zip(row, control))
assert all(x < W//2 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[0] > ref[0] + 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[2] > ref[2] + 4), 'red light beyond its lamp'
def composite_passes(log):
    timing = [line for line in log.splitlines() if 'EFFECTS gpu ms per pass' in line][-1]
    return [part.rsplit(' ', 1)[0].strip() for part in timing.split(': ', 1)[1].split(', ')]


composite_names = composite_passes(final_log)
assert composite_names.index('pre-ao copy') < composite_names.index('world composite'), composite_names
assert 'ao shadowed copy' not in composite_names, composite_names
ao_names = composite_passes(ao_final_log)
assert ao_names.index('pre-ao copy') < ao_names.index('world composite') < ao_names.index('ao shadowed copy'), ao_names

# Relit bloom, unlike direct sun bloom, needs the lamp composite. Exercise
# each consumer independently, then together, with an exact RGBA oracle.
_, lit_bloom_log = run(3, **lamp_options, catalogue_lamps=1, bloom=1)
assert 'CONTACTBLOOM active' in lit_bloom_log and 'ao shadowed copy' in composite_passes(lit_bloom_log)
for strength, glow in [(100, 0), (0, 1), (100, 1)]:
    recovered, recovery_log = run(3, **dict(lamp_options, ao_strength=strength), catalogue_lamps=1,
                                  bloom=glow, test_env=no_lit_copy)
    assert 'WORLDCOMPOSITE active' in recovery_log and 'target ao shadowed scene refused by the test' in recovery_log
    assert recovered == final, f'lamp composite changed after copy failure (AO {strength}, bloom {glow})'
    assert 'CONTACTBLOOM active' not in recovery_log and 'CONTACTAO path=matched' not in recovery_log
print('AO and bloom preserve direct, deferred and relit colour on copy failure')
assert sum(px[2] > ref[2] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)) > 20
assert all(px[0] <= ref[0] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)), 'limit 1 lit the blue lamp'
ao_red = sum(px[2] > ref[2] + 4 for row, control in zip(ao_final, ao_plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps with AO: {ao_red} red pixels lit (without AO: {final_red})')
assert 'WORLDCOMPOSITE active' in ao_final_log and ao_red > final_red // 2, f'AO erased the lamp light: {ao_red} vs {final_red}'
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 ' in one_log, one_log[-1500:]
assert sum(px[2] > 4 for row in one for px in row) == red_lit and all(px[0] <= 4 for row in one for px in row), 'limit 1 kept the wrong lamp'
print(f'local lights: red lamp {red_lit} and blue lamp {blue_lit} pixels in the local-lighting buffer; limit 1 keeps one')

# Active lights debug view (debug=10): shows only active local lights on black (even with AO enabled), and pure black when none are active.
(active_lit, active_lit_log), (active_none, active_none_log) = run_parallel([
    (3, dict(catalogue_lamps=1, ao_debug=10, **ao_lamp_options)),
    (3, dict(catalogue_lamps=0, ao_debug=10, **ao_lamp_options)),
])
assert 'LOCALLIGHTS active map=Kalimdor count=2 batches=1 ' in active_lit_log, active_lit_log[-1500:]
assert 'WORLDCOMPOSITE active' not in active_lit_log and 'CONTACTAO path=matched' not in active_lit_log, active_lit_log[-1500:]
assert active_lit == lit, 'active lights debug view did not match the local-lighting buffer'
assert 'LOCALLIGHTS' not in active_none_log and 'WORLDCOMPOSITE active' not in active_none_log, active_none_log[-1500:]
assert all(px[:3] == (0, 0, 0) for row in active_none for px in row), 'active lights debug view with 0 lights was not black'
print('active lights debug view (debug=10): matches local-lighting buffer with 2 lights and renders black with 0 lights')
assert 'cache missing' not in lamp_log and 'cache missing' not in final_log, lamp_log[-1500:]
assert 'GATE evidence=Shadows accepted=' in no_token_log and 'Local lights' in no_token_log and 'GI' in no_token_log, no_token_log[-800:]
assert no_token_frame != plain and 'LOCALLIGHTS active' in no_token_log and 'WORLDLIGHTING' in no_token_log, no_token_log[-1500:]
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 wide=0 flash=1 ' in flash_log, flash_log[-1500:]
flash_lit = sum(max(px[:3]) > 4 for row in flash_frame for px in row)
assert 20 < flash_lit < W*H//3 and all(px[:3] == (0, 0, 0) for row in flash_frame[:SKY_ROWS] for px in row), flash_lit
print(f'lights: gated keys without a token change nothing; a flash batch lights {flash_lit} buffer pixels')

# Lights-gi step 9 Part B: the receiver marks (src/vklayer/receiver_marks.inl).
check_receiver_marks(run, manifest, original, lamp_options, W, H)

for medium, fog_clear, fog_glow, fog_log in (('imported', imp_clear, imp_glow, imp_log),
                                             ('regional', reg_clear, reg_glow, reg_log)):
    assert f'CATALOGUEFOG active map=Kalimdor medium={medium}' in fog_log, fog_log[-2400:]
    assert 'LOCALLIGHTS' not in fog_log
    changed = sum(p[2] > b[2] + 1 for row, control in zip(fog_glow, fog_clear) for p, b in zip(row, control))
    assert 20 < changed < W*H//3, (medium, changed)
    assert fog_glow[H//2][W//2] == fog_clear[H//2][W//2], f'{medium} lamp crossed foreground depth'
    assert all(p[3] == b[3] for row, control in zip(fog_glow, fog_clear) for p, b in zip(row, control))
    print(f'catalogue fog ({medium}): {changed} pixels lit behind foreground depth')

assert miss_glow == miss_clear and 'CATALOGUEFOG active' not in miss_log, 'lamp scattering used an unavailable terrain field'
assert 'CATALOGUEFOG active' in quad_log, quad_log[-2400:]
assert all(g[:W//2] == c[:W//2] for g, c in zip(quad_glow[SKY_ROWS:], quad_clear[SKY_ROWS:])), 'lamp scattering covered transparent effects'
assert all(a[3] == b[3] for g, c in zip(quad_glow, quad_clear) for a, b in zip(g, c)), 'lamp scattering changed world alpha'

assert 'STOCKM2FOGLIGHT active map=Kalimdor medium=imported' in eqf_log, eqf_log[-2400:]
assert re.search(r'STOCKM2FOGLIGHT trace .*result=accepted binds=1 draws=1 direct=1 indirect=0 withoutJournal=0 .*reads=1 missing=0', eqf_log), eqf_log[-2400:]
assert 'LOCALLIGHTS' not in eqf_log and 'CATALOGUEFOG active' not in eqf_log
changed = sum(px[2] > base[2] + 1 for row, control in zip(eqf_light, eqf_clear) for px, base in zip(row, control))
assert 20 < changed < W*H//3, changed
assert eqf_light[H//2][W//2] == eqf_clear[H//2][W//2]
assert all(px[3] == base[3] for row, control in zip(eqf_light, eqf_clear) for px, base in zip(row, control))
for bank, b_clear, b_dark, b_log in (('invalid', eqf_inv_c, eqf_inv_d, eqf_inv_log),
                                     ('unexecuted', eqf_unx_c, eqf_unx_d, eqf_unx_log)):
    assert b_dark == b_clear and 'STOCKM2FOGLIGHT active' not in b_log, bank
assert eqf_dup_d == eqf_dup_c and 'STOCKM2FOGLIGHT active' not in eqf_dup_log, eqf_dup_log[-2400:]
print(f'stock M2 light fog: {changed} pixels lit. Invalid, unexecuted and already-authored sources were ignored')

assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in eq_log and 'EQUIPMENTLIGHTS' not in eq_off_log, eq_log[-2400:]
assert 'STOCKM2FOGLIGHT' not in eq_log and 'CATALOGUEFOG active' not in eq_log
eq_lit = sum(px[2] > ref[2] + 4 for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
assert 20 < eq_lit < W*H//3, eq_lit
assert eq_on[:SKY_ROWS] == eq_off[:SKY_ROWS], 'equipment light lit the sky'
assert all(px[3] == ref[3] for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
for bank, b_clear, b_dark, b_log in (('invalid', inv_clear, inv_dark, inv_log),
                                     ('unexecuted', unex_clear, unex_dark, unex_log)):
    assert b_dark == b_clear and 'EQUIPMENTLIGHTS' not in b_log, bank
print(f'equipment lights: {eq_lit} receiver pixels lit by one light bank with Fog off; invalid and unexecuted banks add none')
assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in eq_inline_log, ('an inline world pass lost its equipment lights', eq_inline_log[-2400:])
eq_inline_lit = sum(px[2] > ref[2] + 4 for row, control in zip(eq_inline_on, eq_inline_off) for px, ref in zip(row, control))
assert eq_inline_lit == eq_lit, (eq_inline_lit, eq_lit)
assert 'STOCKM2FOGLIGHT active map=Kalimdor medium=imported' in eqf_inline_log, eqf_inline_log[-2400:]
assert eqf_inline_on != eqf_inline_off, 'an inline world pass lost its equipment fog light'
print(f'equipment lights in an inline world pass: {eq_inline_lit} receiver pixels lit')
assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in eq_second_log, ('a two-light shader lost its second light', eq_second_log[-2400:])
assert sum(px[2] > ref[2] + 4 for row, control in zip(eq_second_on, eq_second_off) for px, ref in zip(row, control)) == eq_lit
assert 'EQUIPMENTLIGHTS' not in eq_second_one_log and eq_second_one == eq_second_off, 'a one-light shader read a light it does not use'
assert sum(px[2] > ref[2] + 4 for row, control in zip(current_lit[SKY_ROWS:], old_clear[SKY_ROWS:])
           for px, ref in zip(row, control)) > 100, 'the current torch did not light the test scene'
assert old_lit == old_clear, 'a torch outside the current culling range still lit the ground'
assert 'EQUIPMENTLIGHTS active' not in old_log, 'a stale torch was published'
assert short_lit == short_clear and 'EQUIPMENTLIGHTS active' not in short_log, 'a partial output slot revived a torch'
for kind, i_log in (('indexed', eq_ind_log), ('culled', eq_cull_log)):
    assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in i_log, (f'an {kind} indirect draw lost its equipment light', i_log[-2400:])
assert eq_edit_dark == eq_off, 'a carried light that was turned off still lit the scene'
assert eqf_edit_dark == eqf_clear, 'a carried light that was turned off still lit the fog'
eq_near_lit = sum(px[2] > ref[2] + 4 for row, control in zip(eq_edit_near, eq_off) for px, ref in zip(row, control))
assert 0 < eq_near_lit < eq_lit, ('a shorter distance did not shrink the carried light', eq_near_lit, eq_lit)
print(f'carried light edits: off is dark in the scene and in fog; 8 yards light {eq_near_lit} of {eq_lit} pixels')
print('equipment lights: read from indirect draws, with the commands written by the CPU and by the culling shader')

# The nearer blue source lights the receiver. Only the red lamp initially casts a shadow.
point_shadow_quad = [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)]
point_shadow_lamps = (b'FGL1' + struct.pack('<3I', 2, 48, 2) +
                      struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 0) +
                      struct.pack('<8fQII', 24, -12, -4, .95, 0, 0, 1, 9, 40, 3, 2))
point_shadow_layer, point_shadow_cache = private_layer('catalogue-shadow')
write_world_geometry(point_shadow_quad, faces, cache_root=point_shadow_cache)
copy2(point_shadow_cache / 'Kalimdor/32_32.fg3', point_shadow_cache / 'Kalimdor/32_31.fg3')
(point_shadow_cache / 'lights/Kalimdor.fgl').write_bytes(point_shadow_lamps)
point_shadow_options = dict(lamp_options, directory=point_shadow_layer, haze_scene='catalogue-point-shadow')
cycle_options = dict(point_shadow_options, catalogue_lamps=1, point_shadows=1, point_shadow_slots=4, point_shadow_distance=48,
                     point_shadow_refresh_ms=0, extra_frames=10, test_env={'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '5'},
                     quality={'WorldShadows': 1, 'ShadowStrength': 0})

both_layer, both_cache = private_layer('catalogue-shadow-both')
write_world_geometry(point_shadow_quad, faces, cache_root=both_cache)
copy2(both_cache / 'Kalimdor/32_32.fg3', both_cache / 'Kalimdor/32_31.fg3')
write_world_geometry([(20, 0, -5), (20, 0.1, -5), (20, 0.1, -3), (20, 0, -3)],
                     faces, cache_root=both_cache, tile='31_31', category=1, scene_hash='1' * 64)
(both_cache / 'lights/Kalimdor.fgl').write_bytes(
    point_shadow_lamps[:16] + struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 2) + point_shadow_lamps[64:])
both = dict(point_shadow_options, directory=both_layer, catalogue_lamps=1, catalogue_point_shadows=1)

missing_layer, missing_cache = private_layer('catalogue-shadow-missing')
write_world_geometry(point_shadow_quad, faces, cache_root=missing_cache)
(missing_cache / 'lights/Kalimdor.fgl').write_bytes(point_shadow_lamps)

attached_layer, attached_cache = private_layer('catalogue-shadow-attached')
write_world_geometry([(24.6, -11.6, -4.6), (24.6, -10.4, -4.6), (24.6, -10.4, -3.4), (24.6, -11.6, -3.4)],
                     faces, cache_root=attached_cache)
for tile in ('31_31', '31_32', '32_31', '32_33', '33_31', '33_32', '33_33', '31_33'):
    copy2(attached_cache / 'Kalimdor/32_32.fg3', attached_cache / f'Kalimdor/{tile}.fg3')
(attached_cache / 'lights/Kalimdor.fgl').write_bytes(struct.pack('<4s3I', b'FGL1', 2, 48, 0))
attached_options = dict(point_shadow_options, directory=attached_layer, catalogue_lamps=1, equipment_lights=1,
                        equipment_fog_hash=shader_hash('model.vert.spv'), equipment_fog_bank='valid', extra_frames=14,
                        catalogue_point_shadow='wait', point_shadows=1, point_shadow_slots=4, point_shadow_distance=48,
                        quality={'WorldShadows': 1, 'ShadowStrength': 0})
# The carrier walks five yards while the casters load in the background.
walking_options = dict(attached_options, catalogue_point_shadow=None, extra_frames=50,
                       test_env={'NORTHLIGHT_TEST_EQUIPMENT_WALK': '0.1', 'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '10'})

((base, _), (unshadowed, _), (shadowed, ps_log),
 (serial, _), (concurrent, worker_log), (unclipped, full_log),
 (one, one_log), (budget, budget_log), (_, six_log), (_, cycle_log), (incomplete, incomplete_log),
 (held_dark, _), (held_default, held_default_log), (held_plain, held_plain_log), (held_cast, held_log),
 (held_inner, _), (held_wide, _), (walk_plain, _), (walk_cast, walk_log)) = run_parallel([
    (3, dict(catalogue_lamps=0, **point_shadow_options)),
    (3, dict(catalogue_lamps=1, **point_shadow_options)),
    (3, dict(recreate=True, catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='repeat', **point_shadow_options)),
    (3, dict(catalogue_point_shadow='repeat', **both)),
    (3, dict(extra_frames=8, test_env={'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '10'}, **both)),
    (3, dict(catalogue_point_shadow='unclipped', **both)),
    (3, dict(catalogue_lamps=1, catalogue_point_shadows=1, point_shadow_limit=1, catalogue_point_shadow='repeat', **point_shadow_options)),
    (3, dict(catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='budget', **point_shadow_options)),
    (3, dict(point_shadow_faces_per_frame=6, **cycle_options)),
    (3, dict(point_shadow_faces_per_frame=1, **cycle_options)),
    (3, dict(catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='missing', **dict(point_shadow_options, directory=missing_layer))),
    (3, dict(attached_options, equipment_lights=0)),
    (3, dict(attached_options)),
    (3, dict(attached_light_shadows=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=150, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=300, **attached_options)),
    (3, dict(attached_light_shadows=0, **walking_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=0, **walking_options)),
])

assert unshadowed != base and unshadowed[:SKY_ROWS] == base[:SKY_ROWS], 'the composite did not light the lamps'
assert 'POINTSHADOW cubes ready slots=4' in ps_log and 'POINTSHADOW refresh' in ps_log, ps_log[-2400:]
assert 'POINTSHADOW unavailable' not in ps_log, ps_log[-2400:]
assert ps_log.count('CATALOGUEPOINTSHADOW caster cache ready map=Kalimdor id=40 triangles=2') >= 1, ps_log[-2400:]
assert shadowed[:SKY_ROWS] == unshadowed[:SKY_ROWS] == base[:SKY_ROWS]
assert all(s[i] <= u[i] + 2 for a, orig in zip(shadowed, unshadowed) for s, u in zip(a, orig) for i in range(3)), \
    'a shadowed lamp added light'
shaded = sum(any(s[i] < u[i] - 4 for i in range(3)) for a, orig in zip(shadowed, unshadowed) for s, u in zip(a, orig))
assert 20 < shaded < W*H//2, shaded
print(f'point shadow cubes: {shaded} receiver pixels shaded by the red lamp')

def lamp_redraws(text):
    return [int(n) for n in re.findall(r'POINTSHADOW fixture faces drawn=(\d+) of 6\b', text)]

timed_lamp = dict(cycle_options, fixed_clock=1, point_shadow_refresh_ms=100, point_shadow_adaptive=0, test_env={})
(retried, retry_log), (cycled, elapsed_log), (reusable, reuse_log) = run_parallel([
    (3, dict(timed_lamp, catalogue_point_shadow='discard', point_shadow_faces_per_frame=6, extra_frames=1)),
    (3, dict(timed_lamp, catalogue_point_shadow='wait', point_shadow_faces_per_frame=1, extra_frames=8)),
    (3, dict(timed_lamp, catalogue_point_shadow='reusable', point_shadow_faces_per_frame=6, extra_frames=2)),
])
# The clock stays inside the refresh interval through ten discarded primaries.
# Each must record a full cube. A successfully submitted cube can then be reused.
assert lamp_redraws(retry_log) == [6] * 11, lamp_redraws(retry_log)
assert retried == shadowed, 'discarded lamp recordings changed receiver lighting'

# With 50 ms steps and a 100 ms period, the first cycle starts at 100 and
# ends at 350. At 400 its oldest face is already due. Static scenery stays hot.
assert lamp_redraws(elapsed_log) == [6] + [0] * 7, lamp_redraws(elapsed_log)
assert cycled == shadowed, 'a static cube changed during a face cycle'
# A reusable primary cannot publish a cube. After its pool is freed, a new
# one-time primary can publish again and the next frame can use that cube.
assert lamp_redraws(reuse_log) == [6, 6], lamp_redraws(reuse_log)
assert reusable == shadowed, 'the reusable primary lost lamp shadows'

for source, triangles in ((30, 4), (40, 2)):
    assert f'caster cache ready map=Kalimdor id={source} triangles={triangles} ' in worker_log, worker_log[-2400:]
assert concurrent == serial, 'concurrent point-shadow crops changed the final frame'
assert unclipped == serial, 'per-face clipping changed the lamp shadow'
def face_refs(text, source):
    return int(re.search(rf'caster cache ready map=Kalimdor id={source} .*?faceRefs=(\d+)', text).group(1))
for source, triangles in ((30, 4), (40, 2)):
    assert face_refs(worker_log, source) < face_refs(full_log, source) == triangles * 6

assert 'POINTSHADOW cubes ready slots=1' in one_log, one_log[-2400:]
assert all(o[i] >= s[i] - 2 for a, orig in zip(one, shadowed) for o, s in zip(a, orig) for i in range(3)), 'one slot shaded more than two'
assert budget == unshadowed and 'POINTSHADOW refresh' not in budget_log, 'over-budget geometry reached the point cubes'
assert 'reason=triangle limit exceeded' in budget_log, budget_log[-2400:]
def point_refreshes(text):
    return [line.split('POINTSHADOW refresh map=Kalimdor ')[1] for line in text.splitlines() if 'POINTSHADOW refresh' in line]
assert point_refreshes(six_log) == ['slots=1 faces=6 limit=4'], six_log[-1500:]
assert point_refreshes(cycle_log) == ['slots=1 faces=6 limit=4', 'slots=1 faces=1 limit=4'], cycle_log[-1500:]
assert incomplete == unshadowed and 'POINTSHADOW refresh' not in incomplete_log, 'incomplete geometry reached the point cubes'
assert 'reason=missing required tiles' in incomplete_log, incomplete_log[-2400:]

assert held_default == held_plain and not point_refreshes(held_default_log), 'Quality shadowed a carried light by default'
for log in (held_default_log, held_plain_log):
    assert 'POINTSHADOW cubes ready' not in log and 'POINTSHADOW unavailable' not in log, 'light-only equipment requested a cube array'
assert 'POINTSHADOW cubes ready slots=4' in held_log
held_lit = sum(any(px[i] > ref[i] + 4 for i in range(3)) for row, control in zip(held_default, held_dark) for px, ref in zip(row, control))
assert held_lit > 100, f'Only {held_lit} pixels received the carried light in Quality'
assert 'POINTSHADOW refresh map=Kalimdor slots=1' in held_log, held_log[-1500:]
held_shaded = sum(any(px[i] < ref[i] - 4 for i in range(3)) for row, control in zip(held_cast, held_plain) for px, ref in zip(row, control))
assert held_shaded > 100, f'the attached light cast no shadow: {held_shaded}'
assert held_inner == held_plain, 'a caster inside AttachedShadowInner still shaded the receiver'
assert held_wide == held_cast, 'out-of-range AttachedShadowInner changed the shadow'
# Change only the inner radius on the final frame. At 50 ms per frame the
# last full refresh was 50 ms ago. The other cube is mid-cycle.
radius_edit = dict(attached_options, attached_light_shadows=1, attached_shadow_inner=0, fixed_clock=1,
                   point_shadow_adaptive=0, test_env={'NORTHLIGHT_TEST_LAST_LAMP_INNER_CM': '150'})
held_edit, cycling_edit, equivalent_edit = run_parallel([
    (3, dict(radius_edit, point_shadow_refresh_ms=100, point_shadow_faces_per_frame=6)),
    (3, dict(radius_edit, point_shadow_refresh_ms=0, point_shadow_faces_per_frame=1)),
    # Bypass the INI's 200 cm limit to test the caster cutoff itself.
    # At the native light's maximum range (12 yards), the effective gap stays zero.
    (3, dict(radius_edit, point_shadow_refresh_ms=100, point_shadow_faces_per_frame=6,
             test_env={'NORTHLIGHT_TEST_LAST_LAMP_INNER_CM': '1200'})),
])
for (pixels, log), label in ((held_edit, 'held'), (cycling_edit, 'cycling')):
    draws = lamp_redraws(log)
    assert draws.count(6) == 2 and draws[-1] == 6 and pixels == held_inner, (label, draws, 'stale inner radius')
assert equivalent_edit[0] == held_cast and lamp_redraws(equivalent_edit[1]) == [6] + [0] * 6, lamp_redraws(equivalent_edit[1])
print(f'Carried light illuminates {held_lit} pixels by default. Enabling shadows shades {held_shaded} receiver pixels.')
walk_shaded = sum(any(px[i] < ref[i] - 4 for i in range(3)) for row, control in zip(walk_cast, walk_plain) for px, ref in zip(row, control))
assert abs(walk_shaded - held_shaded) < held_shaded * .2, (f'a moving light shaded {walk_shaded} pixels, a still one {held_shaded}', walk_log[-1500:])
print(f'moving attached light: {walk_shaded} receiver pixels shaded')
check_lamp_shadows(run, write_world_geometry, fixture_dir, out, shader_hash('actor-shadow.vert.spv'))

# The reflector is offscreen and present only in the world cache. The GPU sees
# its bounced light through the CPU-solved probes surrounding the receiver.
reflector_verts = [(-5, -24, -18), (-5, 24, -18), (-5, 24, 18), (-5, -24, 18)]
probe_layer, probe_cache = private_layer('probe-reflector')
write_world_geometry(reflector_verts, faces, normal=(1, 0, 0), cache_root=probe_cache)
probe_lamp_layer, probe_lamp_cache = private_layer('probe-lamp')
write_world_geometry(reflector_verts, faces, normal=(1, 0, 0), cache_root=probe_lamp_cache)
(probe_lamp_cache / 'lights/Kalimdor.fgl').write_bytes(
    struct.pack('<4s3I', b'FGL1', 2, 48, 1) + struct.pack('<8fQII', -4, 0, 0, 0, 25, 0, 0, 3.5, 1, 3, 0))
no_cache_layer, _ = private_layer('no-cache')

probe_options = dict(directory=probe_layer, haze_scene='local-probe-gi', ao_strength=0, haze=0,
                     static_shadows=0, catalogue_lamps=0)
point_options = dict(probe_options, directory=probe_lamp_layer, catalogue_lamps=1)
dyn_options = dict(directory=probe_lamp_layer, haze_scene='static-sun-actor', ao_strength=0, haze=0,
                   static_shadows=0, extra_frames=8)

ray_query_fixtures = ['', 'unsupported', 'missing-function', 'no-budget']
if not os.environ.get(vk_validation.KNOB):   # validation reports the feature this one asks for on purpose
    ray_query_fixtures.append('refused')
# Saved GIRayQuery, launch override, and whether the device is asked for ray queries.
ray_query_settings = [(1, None, True), (1, '0', False), (1, 'true', True), (0, '1', True), (0, 'true', False), (0, None, False)]

((clear, clear_log), (lit, probe_log), (off, off_log), (strong, _),
 (direct_only, _), (point_bounce, point_log),
 (_, dyn_off_log), (_, dyn_on_log), (_, no_cache_log), *ray_query_runs) = run_parallel([
    (3, dict(probe_gi=0, **probe_options)),
    (3, dict(probe_gi=1, **probe_options)),
    (3, dict(probe_gi=1, probe_gi_strength=0, **probe_options)),
    (3, dict(probe_gi=1, probe_gi_strength=200, **probe_options)),
    (3, dict(probe_gi=0, **point_options)),
    (3, dict(probe_gi=1, **point_options)),
    (3, dict(probe_gi=1, gi_dynamic_probes=0, **dyn_options)),
    (3, dict(probe_gi=1, gi_dynamic_probes=1, **dyn_options)),
    (3, dict(catalogue_lamps=1, probe_gi=1, extra_frames=6,
             test_env={'NORTHLIGHT_TEST_PROBE_RETRY_MS': '30', 'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '15'},
             **dict(lamp_options, directory=no_cache_layer))),
    # The actor scene passes its own Vulkan 1.2 features, so the layer has to extend a copy of them.
    *[(3, dict(probe_gi=1,
               test_env={'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_TEST_RAY_QUERY': fixture,
                         'NORTHLIGHT_VKLAYER_GI_MEASURE': '1', 'NORTHLIGHT_TEST_WAIT_LOG': 'complete lighting after'},
               **dict(options, extra_frames=max(options.get('extra_frames', 0), 120))))
      for fixture in ray_query_fixtures for options in (probe_options, dict(dyn_options, gi_dynamic_probes=1))],
    *[(3, dict(probe_gi=1, quality={'GIRayQuery': saved},
               test_env={} if override is None else {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': override}, **options))
      for saved, override, _ in ray_query_settings for options in (probe_options, dict(dyn_options, gi_dynamic_probes=1))],
])
ray_query_setting_runs = ray_query_runs[2 * len(ray_query_fixtures):]
ray_query_runs = ray_query_runs[:2 * len(ray_query_fixtures)]

assert 'LOCALPROBEGI active' not in clear_log
assert re.search(r'LOCALPROBEGI active map=Kalimdor n=\d+ valid=[1-9]\d* ', probe_log), probe_log[-2000:]
assert 'geometry missing' not in probe_log, probe_log[-2000:]   # AC-9's negative: the cache exists
changed = sum(px[2] > ref[2] + 3 for row, control in zip(lit, clear) for px, ref in zip(row, control))
assert 20 < changed < W*H, f'local probe GI changed {changed} receiver pixels'
assert lit[:SKY_ROWS] == clear[:SKY_ROWS], 'local probe GI applied to the sky'
assert all(px[3] == ref[3] for row, control in zip(lit, clear) for px, ref in zip(row, control))
print(f'local probe GI: {changed} receiver pixels lit by a cached offscreen reflector')

assert direct_only == clear, 'direct catalogue lighting reached the visible receiver'
assert 'LOCALPROBEGI catalogue bounce map=Kalimdor points=1' in point_log, point_log[-2000:]
changed = sum(px[1] > ref[1] + 3 for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
assert changed > 20, f'catalogue lamp bounce changed {changed} receiver pixels'
assert point_bounce[:SKY_ROWS] == lit[:SKY_ROWS], 'catalogue bounce lit the sky'
assert all(px[3] == ref[3] for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
print(f'local probe GI catalogue bounce: {changed} receiver pixels lit by the offscreen lamp')
assert 'LOCALPROBEGI active' not in off_log and off == clear, 'GIStrength=0 left probe GI on'
gain = sum(px[2] > ref[2] + 3 for row, control in zip(strong, lit) for px, ref in zip(row, control))
assert gain > 20, f'a stronger GI brightened {gain} receiver pixels'

assert 'LOCALPROBEGI active map=Kalimdor' in dyn_off_log and 'LOCALPROBEGI active map=Kalimdor' in dyn_on_log, dyn_on_log[-1500:]
assert 'LOCALPROBEGI actors' not in dyn_off_log, dyn_off_log[-1500:]
assert 'LOCALPROBEGI actors map=Kalimdor count=1' in dyn_on_log, dyn_on_log[-1500:]
assert no_cache_log.count('LOCALLIGHTS cache missing map=Kalimdor') == 1, no_cache_log[-1500:]
assert no_cache_log.count('LOCALPROBEGI geometry missing map=Kalimdor') == 1, no_cache_log[-1500:]
print('missing world cache: one LOCALLIGHTS and one LOCALPROBEGI line for the map')

# Ray query support is optional: whatever the device answers, it starts and probe GI looks the same.
assert 'GIRAYQUERY off: not requested' in probe_log and 'GIRAYINDEX' not in probe_log, probe_log[-1500:]
ray_query_reasons = {}
for fixture, static_run, actor_run in zip(ray_query_fixtures, ray_query_runs[::2], ray_query_runs[1::2]):
    reasons = [re.findall(r'GIRAYQUERY (.+)', log) for _, log in (static_run, actor_run)]
    assert reasons[0] == reasons[1] and len(reasons[0]) == 1, (fixture, reasons)
    ray_query_reasons[fixture] = reasons[0][0].strip()
    assert all('LOCALPROBEGI active map=Kalimdor' in log for _, log in (static_run, actor_run)), fixture
    gpu_active = ray_query_reasons[fixture] == 'available' and fixture != 'no-budget'
    if gpu_active:
        worst = max(abs(p[i] - q[i]) for row, other in zip(static_run[0], lit) for p, q in zip(row, other) for i in range(3))
        assert worst <= 1, f'ray query case "{fixture}" differed from CPU probe GI by {worst}'
    else:
        assert static_run[0] == lit, f'ray query fallback case "{fixture}" changed probe GI'
    # One GPU static scene per geometry revision, and only on a device that can use it.
    for _, log in (static_run, actor_run):
        indexes = re.findall(r'GIRAYINDEX revision=(\d+) (prepared|on the CPU: Static slice exceeds memory budget)', log)
        assert log.count('GIRAYINDEX') == len(indexes) == (reasons[0][0].strip() == 'available'), (fixture, log[-1500:])
        assert indexes in ([], [('1', 'on the CPU: Static slice exceeds memory budget' if fixture == 'no-budget' else 'prepared')]), (fixture, indexes)
        # Probes are offered to the GPU only with a prepared scene, and actual GPU solves complete.
        batches = re.findall(r'GIRAYBATCH pass=\d+ offered=[1-9]\d* probes=[1-9]\d* supplied=[1-9]\d* ', log)
        assert log.count('GIRAYBATCH') == len(batches) and bool(batches) == (('1', 'prepared') in indexes), (fixture, log[-1500:])
        if ('1', 'prepared') in indexes:
            times = re.search(r'GIRAYINDEX revision=1 prepared .* in [\d.]+ ms capture=([\d.]+) convert=([\d.]+) record=([\d.]+) ms', log)
            assert times and float(times[1]) > 0 and float(times[3]) > 0, (fixture, log[-1500:])
            print(times[0])
            ended = re.search(r'GIRAYTRACE ended builds=([1-9]\d*) submitted=([1-9]\d*) answered=([1-9]\d*)', log)
            assert ended, (fixture, log[-1500:])
        assert 'GIRAYTRACE off' not in log, (fixture, log[-1500:])
if ray_query_reasons[''] == 'available':
    assert ray_query_reasons['unsupported'] == 'off: no rayQuery feature', ray_query_reasons
    assert ray_query_reasons['missing-function'] == 'off: missing vkCmdBuildAccelerationStructuresKHR', ray_query_reasons
    # A driver that can build on the CPU accepts the request the others refuse.
    assert ray_query_reasons.get('refused') in (None, 'off: driver refused a feature', 'available'), ray_query_reasons
else:
    assert all(reason.startswith('off: ') for reason in ray_query_reasons.values()), ray_query_reasons
print(f'optional ray queries: {ray_query_reasons}; probe GI is the same in each')
for index, (_, log) in enumerate(ray_query_setting_runs):
    saved, override, requested = ray_query_settings[index // 2]
    expected = ray_query_reasons[''] if requested else 'off: not requested'
    found = [reason.strip() for reason in re.findall(r'GIRAYQUERY (.+)', log)]
    assert found == [expected], (saved, override, found)
print(f'GIRayQuery setting and launch override: {len(ray_query_settings)} combinations, with and without features the game asks for')


def check_foliage_actor():
    directory, cache = private_layer('probe-foliage-actor')
    # Keep the tile bounds around the hall, then supply a two-material model.
    write_world_geometry([(-60, -60, -20), (60, 60, 30), (0, 0, 0)], [(0, 1, 2, 0)], cache_root=cache)

    def horizontal(z):
        return [(-60, -60, z), (60, -60, z), (60, 60, z), (-60, 60, z)]

    wall = [(-60, -60, -20), (-60, 60, -20), (-60, 60, 30), (-60, -60, 30)]
    quads = [(horizontal(-20), (0, 0, 1), 0), (wall, (1, 0, 0), 0),
             (horizontal(8), (0, 0, -1), 1), (horizontal(14), (0, 0, -1), 1)]
    vertices, faces = bytearray(), bytearray()
    for i, (corners, normal, material) in enumerate(quads):
        for point, uv in zip(corners, [(0, 0), (8, 0), (8, 8), (0, 8)]):
            vertices.extend(struct.pack('<8f', *point, *normal, *uv))
        base = 4 * i
        faces.extend(struct.pack('<8I', base, base+1, base+2, material, base, base+2, base+3, material))
    model = struct.pack('<4s4I', b'FGS2', 2, 4 * len(quads), 2 * len(quads), 2) + vertices + faces
    model += struct.pack('<3fIIfI', .5, .5, .45, 0, 0, 0, 0)
    leaves = bytes((52, 118, 44, 255)) * 2 + bytes((52, 118, 44, 0)) * 2
    model += struct.pack('<3fIIfI', 1, 1, 1, 4, 1, .5, len(leaves)) + leaves
    (cache / 'models' / ('0' * 64 + '.fgs')).write_bytes(model)

    options = dict(directory=directory, haze_scene='static-sun-actor-indirect-indexed', ao_strength=0,
                   haze=0, static_shadows=0, catalogue_lamps=0, probe_gi=1, probe_gi_strength=100,
                   gi_rays=64, gi_bounces=3, extra_frames=300)
    roots = ('0,0,22', '-8,3,24')
    cases = [(root, gpu, dynamic) for root in roots for gpu in (0, 1) for dynamic in (0, 1)]
    jobs = [(3, dict(options, gi_dynamic_probes=dynamic, test_env=dict(
        NORTHLIGHT_VKLAYER_GI_MEASURE='1', NORTHLIGHT_TEST_WAIT_LOG='complete lighting after',
        NORTHLIGHT_TEST_EQUIPMENT_FOG_BANK='indirect', NORTHLIGHT_VKLAYER_GI_RAY_QUERY=str(gpu),
        NORTHLIGHT_TEST_PROBE_GROUP_MS='1', NORTHLIGHT_TEST_ACTOR_ROOT=root))) for root, gpu, dynamic in cases]
    frames = {}
    for key, (frame, log) in zip(cases, run_parallel(jobs)):
        assert 'complete lighting after' in log, (key, log[-1500:])
        if key[1]:
            assert re.search(r'GIRAYTRACE ended builds=\d+ submitted=\d+ answered=[1-9]', log), (key, log[-1500:])
        frames[key] = frame
    # Compare the signed actor corrections, allowing the base lighting itself to differ.
    for root in roots:
        rows = zip(frames[root, 0, 0], frames[root, 0, 1], frames[root, 1, 0], frames[root, 1, 1])
        errors = [sum(abs((gpu_on[c] - gpu_off[c]) - (cpu_on[c] - cpu_off[c])) for c in range(3))
                  for row in rows for cpu_off, cpu_on, gpu_off, gpu_on in zip(*row)]
        assert len(errors) == W * H
        print(f'foliage actor {root}: maximum mean channel error {max(errors)/3:.3f}/255')
        assert max(errors) <= 6, (root, sum(e > 6 for e in errors), 'pixels exceed 2/255')


if ray_query_reasons[''] == 'available':
    check_foliage_actor()
else:
    print('no ray query support: foliage actor comparison pending')
check_ray_query_gi(run_parallel)

# Lights-gi step 16 (AC-6): with both gates off the output equals the build from before the Lights/Gi split.
check_gates_off(run, write_world_geometry, fixture_dir)

vk_validation.check_logs(validation_logs)
