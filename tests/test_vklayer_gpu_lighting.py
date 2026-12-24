#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py
"""Vulkan weather, cached geometry, shadows, local lights and indirect lighting."""
from pathlib import Path
from shutil import copy2
import os
import re
import struct

from vklayer_gpu_harness import (H, SKY_ROWS, W, WHITE, exe, fixture_dir, layer_dir, out, run, run_parallel,
                                 shaders, sun_frames, write_probe_lamp, write_probe_reflector, write_world_geometry,
                                 validation_logs, vk_validation)
from vklayer_terrain_weather_gpu import check_terrain_weather  # noqa: E402
from vklayer_blob_gpu import check_blob_decal  # noqa: E402
from vklayer_weather_texture_gpu import check_weather_textures  # noqa: E402
from vklayer_wmo_gpu import check_wmo_cavity  # noqa: E402
from vklayer_receiver_gpu import check_receiver_marks  # noqa: E402
from vklayer_golden_gpu import check_gates_off  # noqa: E402
from vklayer_lamp_shadow_gpu import check_lamp_shadows  # noqa: E402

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


def weather_record(stage, name):
    profile, module = ('vs_3_0', 'quad.vert.spv') if stage == 'vertex' else ('ps_3_0', 'quad.frag.spv')
    manifest.write_bytes(original + f'record abc {stage} {profile} {module}\nname {name}:0\n'.encode('ascii'))


def weather_pixels(frame):
    assert all(p[3] == WHITE[3] for row in frame for p in row)
    return sum(p != WHITE for row in frame for p in row)


def lens_environment(*, fire=False, roof=False, wall=False):
    z = 5 if roof else -2
    vertices = [(-10, -10, z), (10, -10, z), (10, 10, z), (-10, 10, z)]
    if wall:
        vertices += [(1, -2, -2), (1, 2, -2), (1, 2, 2), (1, -2, 2)]
    triangles = [(index, index + 1, index + 2, 0) for index in range(0, len(vertices), 4)]
    triangles += [(index, index + 2, index + 3, 0) for index in range(0, len(vertices), 4)]
    cache = write_world_geometry(vertices, triangles)
    lights = struct.pack('<4s3I', b'FGL1', 2, 48, int(fire))
    if fire:
        lights += struct.pack('<8fQII', 2, 0, 0, 10, .3, .1, 0, 8, 1, 3, 4)
    (cache / 'lights' / 'Kalimdor.fgl').write_bytes(lights)


try:
    weather_record('pixel', 'snowpoint')
    frame, log = run(3, **weather_options)
    assert weather_pixels(frame) == 0 and 'SNOWLENS active' not in log and 'RAINLENS active' not in log

    weather_record('pixel', 'rain')
    frame, log = run(3, **weather_options)
    assert 4 < weather_pixels(frame) < W*H//8 and 'RAINLENS active' in log
    dry, dry_log = run(3, rain_lens=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'RAINLENS active' not in dry_log

    weather_record('vertex', 'snowpoint')
    frame, log = run(3, snow_frost=0, **weather_options)
    assert weather_pixels(frame) > 4 and 'SNOWLENS active' in log and 'RAINLENS active' not in log
    dry, dry_log = run(3, snow_lens=0, snow_frost=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'SNOWLENS active' not in dry_log

    frost, frost_log = run(3, snow_lens=0, frost_warmup=True, **weather_options)
    assert weather_pixels(frost) > 4 and 'FROST active' in frost_log and 'SNOWLENS active' not in frost_log
    assert all(p == WHITE for row in frost[H*2//5:H*3//5] for p in row[W*2//5:W*3//5])
    assert any(p != WHITE for row in frost[:12] for p in row)

    # D3D9's WeatherWindDirection default (360) follows the game's wind; the fixture has none, so pin a heading.
    lens_root = out / 'lens-settings-root'
    lens_root.mkdir(parents=True, exist_ok=True)
    lens_options = dict(**weather_options, directory=fixture_dir, settings_root=lens_root, haze_scene='lens', snow_lens=0,
                        quality={'WeatherWindDirection': 0})
    lens_environment()
    cold, cold_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(fire=True)
    warm, warm_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(fire=True, wall=True)
    screened, screened_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(roof=True)
    sheltered, sheltered_log = run(3, frost_warmup=True, **lens_options)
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

    weather_record('pixel', 'rain')
    _, roof_rain_log = run(3, frost_warmup=True, **lens_options)
    assert 'WEATHERLENS exposure=sheltered' in roof_rain_log and 'RAINLENS active' not in roof_rain_log
    lens_environment()
    _, exposed_rain_log = run(3, frost_warmup=True, **lens_options)
    assert 'WEATHERLENS exposure=outdoors' in exposed_rain_log and 'RAINLENS active' in exposed_rain_log

    weather_record('vertex', 'sand')
    frame, log = run(3, **weather_options)
    assert weather_pixels(frame) > W*H//100 and 'SANDLENS active' in log and 'sand veil' in log and 'sand grains' in log
    attachment, _ = run(3, attachment_only_view=True, **weather_options)
    assert weather_pixels(attachment) > W*H//100, 'sand must work without sampling the world attachment'
    dry, dry_log = run(3, sand_lens=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'SANDLENS active' not in dry_log
finally:
    manifest.write_bytes(original)

# The caster is present only in the world cache. It projects onto a separate
# opaque plane in the synthetic world image.
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)])
shadow_options = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0)
clear, clear_log = run(3, static_shadows=0, **shadow_options)
shadowed, shadow_log = run(3, static_shadows=125, **shadow_options)
assert 'STATICSUN active' not in clear_log and 'STATICSUN active' in shadow_log, shadow_log[-1600:]
assert 'STATICSUN native owned=1 readable=1' in shadow_log, shadow_log[-1600:]
# Lights-gi step 5: the D3D9 lighting buffer is drawn into its own targets and changes no pixel yet. With the directional visibility
# resolved this frame the entry is WorldLightingSoft; both gates off draw nothing.
assert 'WORLDLIGHTING' not in shadow_log and 'WORLDLIGHTING' not in clear_log, shadow_log[-1600:]
lighting_shadowed, lighting_log = run(3, static_shadows=125, catalogue_lamps=1, **shadow_options)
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
gi_shadowed, gi_log = run(3, static_shadows=125, probe_gi=1, **shadow_options)
assert 'WORLDCOMPOSITE active map=Kalimdor local=0 shadowed=1 gi=1' in gi_log and 'LOCALLIGHTS' not in gi_log, gi_log[-1600:]
gi_luma = sum(sum(px[:3]) for row in gi_shadowed for px in row) / (3 * W * H)
assert gi_luma > 20, gi_luma
print(f'WorldComposite, Lights off and GI on (no local texel): mean channel {gi_luma:.1f}')
# Lights-gi step 6: the light history. Four recordings of the same pose (sun_step='same'): the first has nothing to accept, the next
# three accumulate. The produced light is read by steps 7-8, so the convergence itself is asserted through the accept state log.
# With the directional visibility resolved the distance pass and RemovalSmooth run and TemporalLight leaves its distance unbound.
_, history_log = run(3, sun_step='same', static_shadows=125, catalogue_lamps=1, **shadow_options)
history_lines = [l for l in history_log.splitlines() if 'LIGHTHISTORY' in l]
assert len(history_lines) == 2 and 'LIGHTHISTORY reset removal=1 distance=normals' in history_lines[0] and \
       'LIGHTHISTORY accepted removal=1 distance=normals' in history_lines[1], history_lines
# A 50-yard camera jump on the fourth frame drops the history (TemporalInfo c57.x = 0).
_, jump_log = run(3, sun_step='same', static_shadows=125, catalogue_lamps=1, light_history_jump=50, **shadow_options)
jump_lines = [l.split('LIGHTHISTORY ')[1].split()[0] for l in jump_log.splitlines() if 'LIGHTHISTORY' in l]
assert jump_lines == ['reset', 'accepted', 'reset'], jump_lines
_, native_log = run(3, static_shadows=125, native_shadow_on=1, **shadow_options)
assert 'STATICSUN active' not in native_log and 'STATICSUN native owned=0 readable=1' in native_log, native_log[-1600:]
print('static sun: client producer on -> Northlight static sun stays off')
_, provider_log = run(3, static_shadows=125, shadow_provider=0, pivot_correction=0, cache_slices=2, **shadow_options)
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
for view in (2, 3):
    buffer, _ = run(3, static_shadows=125, catalogue_lamps=1, local_lighting_view=view, **shadow_options)
    marked = {(x, y) for y, row in enumerate(buffer) for x, px in enumerate(row) if max(px[:3]) > 8}
    assert shadow_mask <= marked and len(marked - near_mask) < len(shadow_mask) // 4, (view, len(shadow_mask), len(marked), len(marked - near_mask))
unlit, _ = run(3, static_shadows=0, catalogue_lamps=1, local_lighting_view=2, **shadow_options)
assert all(max(px[:3]) <= 8 for row in unlit for px in row), 'the lighting buffer holds light with no shadow'
print(f'lighting buffer: {len(shadow_mask)} shadowed pixels non-zero in the buffer view, none without shadows')

def shadow_darkness_total(frame, baseline):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline) for px, ref in zip(row, control))

# D3D9 shades shadows after its pre-AO copy, so the copy that AO and bloom read holds none.
_, order_log = run(3, static_shadows=125, **dict(shadow_options, ao_strength=100))
assert 'STATICSUN active map=Kalimdor strength=125 afterPreAo=1' in order_log, order_log[-1600:]
# Pass timings merge passes by name and list each at its first occurrence. The pre-AO copy and the apply's copy have
# names of their own, so the apply provably comes after the copy that AO and bloom read.
timing = [l for l in order_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1]
names = [part.rsplit(' ', 1)[0].strip() for part in timing.split(': ', 1)[1].split(', ')]
assert names.index('actor sun map') < names.index('pre-ao copy') < names.index('static sun copy') < names.index('static sun resolve') < names.index('ao'), names
assert names.index('static sun map convert') < names.index('static sun visibility') < names.index('static sun resolve'), names
print('static sun: actor map first, AO last')

# The AO composite replaces the colour from a copy, so that copy must hold the shadow or AO erases it.
ao_options = dict(shadow_options, ao_strength=100)
ao_clear, _ = run(3, static_shadows=0, **ao_options)
ao_shadowed, _ = run(3, static_shadows=125, **ao_options)
ao_changed = sum(px[2] < ref[2] - 4 for row, control in zip(ao_shadowed, ao_clear) for px, ref in zip(row, control))
assert ao_changed > changed // 2, f'AO erased the static shadow: {ao_changed} darkened pixels with AO vs {changed} without'
assert 'ao shadowed copy' in [part.rsplit(' ', 1)[0].strip() for part in
                              [l for l in order_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1].split(': ', 1)[1].split(', ')]
print(f'static sun with AO: {ao_changed} receiver pixels darkened')

# D3D9's receiver keys: SoftShadows, ShadowStrength, ShadowContactRadius and ShadowSoftness change the image as on D3D9.
soft_frame, _ = run(3, static_shadows=125, soft_shadows=1, **shadow_options)
hard_frame, _ = run(3, static_shadows=125, soft_shadows=0, **shadow_options)
assert soft_frame != hard_frame, 'SoftShadows=0 and 1 gave the same penumbra'
assert shadow_darkness_total(hard_frame, clear) > 20, 'the hard filter drew no shadow'
weak_frame, _ = run(3, static_shadows=20, **shadow_options)
assert shadow_darkness_total(weak_frame, clear) < shadow_darkness_total(shadowed, clear), 'ShadowStrength=20 is not lighter than 125'
zero_frame, _ = run(3, static_shadows=0, **shadow_options)
assert zero_frame == clear, 'ShadowStrength=0 changed the image'
wide_frame, _ = run(3, static_shadows=125, shadow_contact=250, **shadow_options)
tight_frame, _ = run(3, static_shadows=125, shadow_contact=50, **shadow_options)
assert wide_frame != tight_frame, 'ShadowContactRadius did not change the contact band'
print('static sun receiver: SoftShadows, ShadowStrength and ShadowContactRadius change the image')

# A sun direction step crossfades the old and the new occlusion over one second, as D3D9 does (src/world/shadow_transition.h). The exe
# records four frames over the same images with a fake clock (1000, 1100, 1600, 2600 ms): the sun moves one ShadowDirectionSteps=512
# lattice cell (a jump of .00186, under .002, so the history is kept) at the second frame, which starts the fade at weight 0; the third
# is half-way, the fourth is past the end. A steep sun and a tall caster put the shadow's top edge in view, where one cell moves it by
# a few map texels (the default pose's shadow moves under a texel, which a hard filter cannot show).
write_world_geometry([(24, -4, -60), (24, 4, -60), (24, 4, 18), (24, -4, 18)], [(0, 1, 2, 0), (0, 2, 3, 0)])
def sun_fade_frames(sun_step, **options):
    sun_frames.clear()
    first, log = run(3, sun_step=sun_step, static_shadows=125, shadow_direction_steps=512, **dict(shadow_options, **options))
    raw = {'': bytes(c for row in first for px in row for c in px)}
    raw.update(sun_frames)
    return raw, log

def frame_diff(a, b):
    return sum(abs(a[i] - b[i]) for i in range(0, len(a), 4)), sum(a[i:i + 3] != b[i:i + 3] for i in range(0, len(a), 4))

for soft in (1, 0):
    stepped, step_log = sun_fade_frames('step', soft_shadows=soft)
    still, still_log = sun_fade_frames('same', soft_shadows=soft)
    assert step_log.count('STATICSUN fade start cascade=near') == 1, step_log[-1600:]
    assert 'STATICSUN fade start' not in still_log, still_log[-1600:]
    assert len(set(still.values())) == 1, 'a still sun changed the image'
    assert stepped[''] != stepped['.sunend'], f'SoftShadows={soft}: one lattice cell did not move the shadow'
    assert stepped['.sunfade'] != stepped[''] and stepped['.sunfade'] != stepped['.sunend'], f'SoftShadows={soft}: the mid-fade frame equals an endpoint'
    assert stepped['.sunfade'] != stepped['.sunstep'], f'SoftShadows={soft}: the fade did not advance'
    print(f'static sun fade SoftShadows={soft}: shadow pixels vs start {frame_diff(stepped[".sunfade"], stepped[""])[1]}, vs end {frame_diff(stepped[".sunfade"], stepped[".sunend"])[1]}')
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)], [(0, 1, 2, 0), (0, 2, 3, 0)])
print('static sun fade: a direction step crossfades; a still sun does not (SoftShadows=1 and 0)')

# Lights-gi step 16: light-history convergence. With Lights on, four recordings of a still scene give one image (the accepted history
# keeps its light), and a camera jump that drops the history converges to that same image on the next frames.
steady_history, _ = sun_fade_frames('same', catalogue_lamps=1)
jumped_history, _ = sun_fade_frames('same', catalogue_lamps=1, light_history_jump=50)
assert len(set(steady_history.values()) | set(jumped_history.values())) == 1, 'the light history did not converge to a steady image'
print('light history: a still scene and a dropped history converge to one image')

# Move the wall closer so its shadow covers enough of the fog between the camera and the receiver.
write_world_geometry([(12, -4, 0), (12, 4, 0), (12, 4, 12), (12, -4, 12)], [(0, 1, 2, 0), (0, 2, 3, 0)])
fog_shadow_options = dict(shadow_options, haze_scene='static-sun-fog', static_shadows=125, worldfog=1,
                          fogterrain=0, fognoise=0, static_shadow_far=0)
clear_fog, clear_fog_log = run(3, godrays=0, **fog_shadow_options)
shadow_fog, shadow_fog_log = run(3, godrays=1, **fog_shadow_options)
assert all('STATICSUN active' in log for log in (clear_fog_log, shadow_fog_log))
assert 'WORLDFOG static sun shadows active' not in clear_fog_log
assert 'WORLDFOG static sun shadows active' in shadow_fog_log
changed_fog = sum(max(ref[i] - px[i] for i in range(3)) >= 2
                  for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
assert changed_fog > 20, f'static shadows did not change imported scattering ({changed_fog} pixels)'
assert all(px[3] == ref[3] for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
print(f'static sun fog: {changed_fog} pixels darkened by shadowing the medium')

# Beyond the near fade, only the far cascade darkens the scene. The far
# arena's packed alpha keeps the transparent half of the stored caster open.
faces = [(0, 1, 2, 0), (0, 2, 3, 0)]
write_world_geometry([(138, -20, 0), (138, 20, 0), (138, 20, 28), (138, -20, 28)], faces, cutout=True)
far_options = dict(shadow_options, haze_scene='static-sun-far')
clear, _ = run(3, static_shadows=0, **far_options)
near_only, near_log = run(3, static_shadows=125, static_shadow_far=0, **far_options)
with_far, far_log = run(3, static_shadows=125, **far_options)
assert near_only == clear and 'STATICSUN far active' not in near_log
assert 'STATICSUN far active' in far_log, far_log[-1500:]
def shadow_darkness(frame, baseline, start=0, end=W):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline)
               for px, ref in zip(row[start:end], control[start:end]))

assert shadow_darkness(with_far, clear, W//2) > 400, 'far caster did not shade the opaque half'
assert shadow_darkness(with_far, clear, 0, W//2-2) < 30, 'far alpha cutout shaded the clear half'
assert with_far[:SKY_ROWS] == clear[:SKY_ROWS], 'far cascade darkened the sky'
assert all(px[3] == ref[3] for row, control in zip(with_far, clear) for px, ref in zip(row, control))

# Terrain casters load out to the regional reach (1120 by default), models only to the far crop (512). The sun sits
# up-sun along +y, behind the receiver's facing side: the same plane 560 yards out shades the far receiver as terrain
# (category 0) and does not as a model (category 2). Its distance along the light stays inside the 1280-yard depth span.
low_sun = dict(far_options, sun_direction='-.2,.96,.2')
both_sides = faces + [(0, 2, 1, 0), (0, 3, 2, 0)]
near_quad = [(100, 90, 0), (100, 91, 0), (100, 91, 1), (100, 90, 1)]
far_quad = [(-300, 560, 0), (300, 560, 0), (300, 560, 120), (-300, 560, 120)]
def far_plane(category):
    for stale in (out / 'world-cache' / 'Kalimdor').glob('*.fg3'):
        stale.unlink()
    write_world_geometry(near_quad, faces)
    write_world_geometry(far_quad, both_sides, tile='30_32', category=category, scene_hash='1' * 64)
clear, _ = run(3, static_shadows=0, **low_sun)
far_plane(2)
as_model, model_log = run(3, static_shadows=125, **low_sun)
far_plane(0)
as_terrain, terrain_log = run(3, static_shadows=125, **low_sun)
assert 'STATICSUN terrain cache ready' in terrain_log and 'SHADOWRANGE map=Kalimdor zone=0 reach=1120' in terrain_log, terrain_log[-1500:]
assert shadow_darkness(as_model, clear) < 100, 'a model beyond the far crop cast a shadow'
assert shadow_darkness(as_terrain, clear) > 400, 'terrain beyond the far crop did not shade the receiver'
# Without the neighbouring tile the world cache has no terrain: the client renders, the reach logs, the terrain is skipped.
(out / 'world-cache' / 'Kalimdor' / '30_32.fg3').unlink()
no_terrain, missing_log = run(3, static_shadows=125, **low_sun)
assert 'STATICSUN terrain cache refused' in missing_log and shadow_darkness(no_terrain, clear) < 100, missing_log[-1500:]
print(f'static sun terrain reach: terrain beyond the far crop shades ({shadow_darkness(as_terrain, clear)}), a model does not')
write_world_geometry([(138, -20, 0), (138, 20, 0), (138, 20, 28), (138, -20, 28)], faces, cutout=True)

# Within the overlap, shared coverage interpolates toward the far result
# instead of fading a continuous shadow into the lit scene.
write_world_geometry([(31, -4.3, -2.2), (31, 4.3, -2.2), (31, 4.3, 10.8), (31, -4.3, 10.8)], faces, untextured_cutoff=.5)  # receiver depth .9364 sits in the near fade band (D3D9's .72-.90 of NearRadius); a depth sweep showed near-only darkness falling from full at .9361 to none at .9367 while the far map fills it in
blend_options = dict(shadow_options, haze_scene='static-sun-blend')
clear, _ = run(3, static_shadows=0, **blend_options)
near_only, _ = run(3, static_shadows=125, static_shadow_far=0, **blend_options)
with_far, _ = run(3, static_shadows=125, **blend_options)
near_darkness = shadow_darkness(near_only, clear)
blended_darkness = shadow_darkness(with_far, clear)
# D3D9's receiver weights the far cascade only past .72 of the near radius in light space (shadowNearBlend). This receiver
# lies inside that, so the far map must not change what the near map already shades; the blend math itself is D3D9's compiled HLSL.
assert near_darkness > 400 and blended_darkness >= near_darkness * .98, (near_darkness, blended_darkness)
print(f'static sun far: cutout coverage and near/far overlap passed ({near_darkness}, {blended_darkness})')

# The cascades follow ShadowDirectionSteps and the near/far intervals (log: first pass renders both, with the interval).
_, cadence_log = run(3, static_shadows=125, far_shadow_interval=4, near_shadow_interval=1, shadow_direction_steps=256, **blend_options)
assert 'STATICSUN cascade near action=R reason=invalid interval=1' in cadence_log, cadence_log[-1600:]
assert 'STATICSUN cascade far action=R reason=invalid interval=4' in cadence_log, cadence_log[-1600:]
steps_frame, _ = run(3, static_shadows=125, shadow_direction_steps=256, **blend_options)
fine_frame, _ = run(3, static_shadows=125, shadow_direction_steps=2048, **blend_options)
print(f'static sun cascades: cadence logged; coarse vs fine direction lattice differ in {sum(a != b for ra, rb in zip(steps_frame, fine_frame) for a, b in zip(ra, rb))} pixels')

# The receiver is behind the model. The static caster in the separate cache
# lies farther from the sun and cannot shade the receiver.
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)], faces)
actor_options = dict(shadow_options, haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0)
clear, _ = run(3, actor_shadows=0, **actor_options)
shadowed, actor_log = run(3, actor_shadows=1, **actor_options)
# The real client's rigid (one-bone) M2 draws reach the layer with a palette like skinned ones; their pipeline has bone indices
# (location 7) and no blend weights (location 6). The fixture's rigid pose is the same draw on such a pipeline.
rigid_options = dict(actor_options, haze_scene='static-sun-actor-rigid')
rigid, rigid_log = run(3, actor_shadows=1, **rigid_options)
assert 'STATICSUN actors active' in actor_log and 'STATICSUN actors active' in rigid_log, rigid_log[-1600:]
assert shadow_darkness(shadowed, clear) > 400 and shadow_darkness(rigid, clear) > 400, 'a direct actor did not cast its world shadow'
assert rigid == shadowed, 'a rigid pipeline cast a different shadow from the skinned one'
assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS]
assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
print('actor sun map: skinned and rigid direct draws cast the same shadow')

# Selection (D3D9's ActorShadowRadius, ActorShadowBudgetMiB, MinSkinnedTriangles, ActorShadowCpuMs). The fixture actor is one
# four-index strip (the layer counts indices/3 = 1), so a floor of 500 removes it and a floor of 1 keeps it. The radius and the budget keep a lone actor (D3D9's radius filter judges
# actors against the player's own body, and the fixture has one actor); the log line carries the effective radius.
floor_frame, floor_log = run(3, actor_shadows=1, min_skinned=500, **actor_options)
assert floor_frame == clear and 'ACTORSHADOW selected=0' in floor_log, floor_log[-1600:]
kept_frame, kept_log = run(3, actor_shadows=1, min_skinned=1, actor_radius=40, actor_budget=16, actor_cpu=3, **actor_options)
assert kept_frame == shadowed and 'ACTORSHADOW selected=1 radius=40 level=0' in kept_log, kept_log[-1600:]
open_frame, open_log = run(3, actor_shadows=1, actor_radius=0, **actor_options)
assert open_frame == shadowed and 'ACTORSHADOW selected=1 radius=0 level=0' in open_log, open_log[-1600:]
# A rigid draw is exempt from the floor, as D3D9's small() exempts rigid draws: the same one-triangle draw on a rigid pipeline stays.
rigid_floor, rigid_floor_log = run(3, actor_shadows=1, min_skinned=500, **rigid_options)
assert rigid_floor == shadowed and 'ACTORSHADOW selected=1' in rigid_floor_log, rigid_floor_log[-1600:]
print('actor selection: the triangle floor removes the actor; radius, budget and CPU budget keep a lone actor; rigid is exempt')

# ActorShadowDetail: 1 rasters the actor into D3D9's 1024 map of 24 yards around the pivot and filters it with the compiled
# contact-hardening entry; 0 puts the actor into the near cascade (merged into the converted near map). Both cast; the edges differ.
coarse_frame, coarse_log = run(3, actor_shadows=1, actor_detail=0, **actor_options)
near_frame, near_log = run(3, actor_shadows=1, actor_detail=1, **actor_options)  # the fixture root is 11 yards from the pivot: outside the map
fine_frame, fine_log = run(3, actor_shadows=1, actor_detail=1, actor_in_detail=1, **actor_options)
assert near_frame == coarse_frame, 'an actor outside the detail map left the near cascade'
assert 'ACTORSHADOW detail map inside=0' not in fine_log and 'ACTORSHADOW detail map' in fine_log and 'ACTORSHADOW detail map' not in coarse_log, fine_log[-1600:]
assert shadow_darkness(coarse_frame, clear) > 400 and shadow_darkness(fine_frame, clear) > 400, 'an actor detail setting lost the shadow'
assert coarse_frame != fine_frame, 'ActorShadowDetail 0 and 1 gave the same actor shadow edges'
# The detail map is 4x finer than the near cascade, so its shadow is no wider. A visibility pass that read the 1024 map at the 256 tile
# step (ActorInfo.y left at 1/256) spread the same actor over 22% more pixels (550 against 452); the sharp map gives 442.
actor_clear, _ = run(3, actor_shadows=0, **actor_options)
def shadow_pixels(frame):
    dark = [max(0, ref[2] - px[2]) for row, control in zip(frame, actor_clear) for px, ref in zip(row, control)]
    limit = max(dark) * .1
    return sum(1 for v in dark if v > limit)
assert shadow_pixels(fine_frame) < shadow_pixels(coarse_frame) * 1.1, (shadow_pixels(fine_frame), shadow_pixels(coarse_frame))
print(f'actor detail map: detail 0 and 1 differ in {sum(a != b for ra, rb in zip(coarse_frame, fine_frame) for a, b in zip(ra, rb))} pixels')
# Project just the actor onto the wall. The static caster cannot shade it.
# The uniform entry and PCSS with zero softness must reconstruct the same edge.
def actor_edge(soft, softness):
    frame, log = run(3, actor_shadows=1, actor_detail=1, actor_in_detail=1,
                     soft_shadows=soft, shadow_softness=softness, **actor_options)
    assert 'ACTORSHADOW detail map inside=1' in log
    assert shadow_darkness(frame, actor_clear) > 400
    return frame

hard_actor = actor_edge(0, 100)
assert actor_edge(1, 0) == hard_actor, 'zero softness changed the uniform actor shadow'
def changed_actor_pixels(frame):
    return sum(a != b for row, control in zip(frame, hard_actor) for a, b in zip(row, control))

mid_changes = changed_actor_pixels(actor_edge(1, 25))
wide_changes = changed_actor_pixels(actor_edge(1, 100))
assert 0 < mid_changes < wide_changes, (mid_changes, wide_changes)
print(f'actor PCSS: zero matches uniform, changed pixels at 25 and 100 are {mid_changes} and {wide_changes}')

# The far cascade replays the selected actors with its own matrix (D3D9 world_directional_pass.inl:324-346). The actor is 100 yards out,
# beyond the near map (48 yards around the pivot), under a low sun that throws its shadow onto the far wall; only the far map can
# carry it. A small far caster out of view keeps the far map alive. Sweep, 2026-12-07: 24 yd casts with either map, 100 yd only with the far one.
write_world_geometry([(150, -1, 60), (150, 1, 60), (150, 1, 62), (150, -1, 62)], faces)
far_scene = dict(shadow_options, haze_scene='static-sun-actor-far', static_shadows=125, actor_distance=100, sun_direction='-.8,0,.6')
((far_off, _), (far_on, far_actor_log), (near_off, _), (near_on, _)) = run_parallel([
    (3, dict(actor_shadows=0, **far_scene)),
    (3, dict(actor_shadows=1, **far_scene)),
    (3, dict(actor_shadows=0, **dict(far_scene, static_shadow_far=0))),
    (3, dict(actor_shadows=1, **dict(far_scene, static_shadow_far=0))),
])
assert 'actor far map' in far_actor_log, far_actor_log[-1600:]
assert shadow_darkness(far_on, far_off) > 400, 'an actor beyond the near cascade did not cast on a far receiver'
assert shadow_darkness(near_on, near_off) == 0, 'the near cascade shaded an actor that lies beyond it'
print(f'actor far cascade: shadow {shadow_darkness(far_on, far_off)} on the far wall with the far map, {shadow_darkness(near_on, near_off)} without')
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)], faces)

# Indirect actor draws are split per sub-draw: the ones whose palette root lies in the detail map go there, the rest stay in the near cascade.
indirect_detail_options = dict(actor_options, haze_scene='static-sun-actor-indirect-indexed')
((indirect_coarse, indirect_coarse_log), (indirect_outside, indirect_outside_log),
 (indirect_fine, indirect_fine_log), (indirect_clear, _)) = run_parallel([
    (3, dict(actor_shadows=1, actor_detail=0, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=0, **indirect_detail_options)),
])
assert 'ACTORSHADOW detail map' in indirect_fine_log and 'split=1' in indirect_fine_log, indirect_fine_log[-1600:]
assert shadow_darkness(indirect_coarse, indirect_clear) > 400 and shadow_darkness(indirect_fine, indirect_clear) > 400, 'a split indirect actor lost its shadow'
assert indirect_fine != indirect_coarse, 'the detail map did not change the indirect actor shadow'
assert indirect_outside == indirect_coarse, 'an indirect actor outside the detail map left the near cascade'
print('indirect actor detail map: sub-draws split between the near cascade and the detail map')

# The executed GPU commands supply firstInstance and the count. Only the
# skinned draw whose projection rows match the active world can cast a shadow.
indirect_actor_sun = []
for indirect_kind in ('indexed', 'nonindexed'):
    options = dict(actor_options, haze_scene=f'static-sun-actor-indirect-{indirect_kind}')
    clear, _ = run(3, actor_shadows=0, **options)
    shadowed, log = run(3, actor_shadows=1, **options)
    rejected_options = dict(options, haze_scene=options['haze_scene']+'-rejected')
    rejected, _ = run(3, actor_shadows=1, **rejected_options)
    rejected_ref, _ = run(3, actor_shadows=0, **rejected_options)
    darkness = shadow_darkness(shadowed, clear)
    assert 'STATICSUN actor indirect replay batches=1' in log, log[-1600:]
    assert darkness > 400, f'{indirect_kind} actor did not cast a shadow'
    assert rejected == rejected_ref, f'{indirect_kind} foreign projection or zero valid count cast a shadow'
    assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS]
    assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
    indirect_actor_sun.append((shadowed, darkness))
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
# Lights-gi step 7: the lamps are summed into D3D9's half-resolution local-lighting buffer. The buffer is read through the
# fixture debug view (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW replaces the frame by it) until step 8 composites it into the image.
plain, plain_log = run(3, catalogue_lamps=0, **lamp_options)
clear, clear_log = run(3, catalogue_lamps=0, local_lighting_view=1, **lamp_options)
lit, lamp_log = run(3, catalogue_lamps=1, local_lighting_view=1, **lamp_options)
assert 'LOCALLIGHTS' not in clear_log and clear == plain, 'a gate that is off produced a local-lighting buffer'
assert 'LOCALLIGHTS active map=Kalimdor count=2 batches=1 ' in lamp_log, lamp_log[-1500:]
assert 'WORLDLIGHTING' not in clear_log and 'WORLDLIGHTING entry=WorldLightingUnshadowed sun=0' in lamp_log, lamp_log[-1500:]
# Directional shadows off: no visibility, so no distance pass or RemovalSmooth, and TemporalLight writes the distance itself.
assert 'LIGHTHISTORY reset removal=0 distance=temporal' in lamp_log, lamp_log[-1500:]
# The red lamp (24, 0, -4) and the blue lamp (24, -12, -4) have 9-yard radii: each lights its own receiver pixels, nothing else.
red_lit = sum(px[2] > 4 for row in lit for px in row)
blue_lit = sum(px[0] > 4 for row in lit for px in row)
assert red_lit > 20 and blue_lit > 20 and red_lit + blue_lit < W*H//3, (red_lit, blue_lit)
assert all(px[:3] == (0, 0, 0) for row in lit[:SKY_ROWS] for px in row), 'catalogue lamp lit the sky'
# Outside the radii: the red lamp is centred on screen (its 9-yard sphere spans about x 127-192), the blue lamp lies to its left
# (x 49-120). Nothing is lit left of 40 or right of 220, the blue light stays left of the red lamp's centre, and the red light
# stays out of the blue lamp's side.
lit_x = [x for row in lit for x, px in enumerate(row) if px[:3] != (0, 0, 0)]
assert min(lit_x) >= 40 and max(lit_x) < 220, (min(lit_x), max(lit_x))
assert all(x < W//2 for row in lit for x, px in enumerate(row) if px[0] > 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row in lit for x, px in enumerate(row) if px[2] > 4), 'red light beyond its lamp'
# Lights-gi step 8: WorldComposite reads the buffer, so the lamps are in the final image (the pixel check step 7 moved to the view).
final, final_log = run(3, catalogue_lamps=1, **lamp_options)
assert 'WORLDCOMPOSITE active map=Kalimdor local=1 ' in final_log and 'STATICSUN active' not in final_log, final_log[-1500:]
final_red = sum(px[2] > ref[2] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
final_blue = sum(px[0] > ref[0] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps: final image red {final_red} and blue {final_blue} pixels lit (buffer: {red_lit}, {blue_lit})')
assert final_red > 20 and final_blue > 20 and final_red + final_blue < W*H//3, (final_red, final_blue)
assert final[:SKY_ROWS] == plain[:SKY_ROWS], 'catalogue lamp lit the sky'
assert all(px[3] == ref[3] for row, control in zip(final, plain) for px, ref in zip(row, control))
assert all(x < W//2 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[0] > ref[0] + 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[2] > ref[2] + 4), 'red light beyond its lamp'
# The scene copy is taken whenever the composite runs, with AO and bloom both off, and so is the post-composite copy.
composite_timing = [l for l in final_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1]
composite_names = [part.rsplit(' ', 1)[0].strip() for part in composite_timing.split(': ', 1)[1].split(', ')]
assert composite_names.index('pre-ao copy') < composite_names.index('world composite') < composite_names.index('ao shadowed copy'), composite_names
# One lamp (the nearer red one) lights only its own side.
final_one, _ = run(3, catalogue_lamps=1, catalogue_lamp_limit=1, **lamp_options)
assert sum(px[2] > ref[2] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)) > 20
assert all(px[0] <= ref[0] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)), 'limit 1 lit the blue lamp'
# AO on with one lamp: the AO composite reads the post-composite copy, so the lamp's light survives it.
ao_lamp_options = dict(lamp_options, ao_strength=100)
ao_plain, _ = run(3, catalogue_lamps=0, **ao_lamp_options)
ao_final, ao_final_log = run(3, catalogue_lamps=1, **ao_lamp_options)
ao_red = sum(px[2] > ref[2] + 4 for row, control in zip(ao_final, ao_plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps with AO: {ao_red} red pixels lit (without AO: {final_red})')
assert 'WORLDCOMPOSITE active' in ao_final_log and ao_red > final_red // 2, f'AO erased the lamp light: {ao_red} vs {final_red}'
# LocalLightLimit=1 keeps one lamp (the nearer red one).
one, one_log = run(3, catalogue_lamps=1, catalogue_lamp_limit=1, local_lighting_view=1, **lamp_options)
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 ' in one_log, one_log[-1500:]
assert sum(px[2] > 4 for row in one for px in row) == red_lit and all(px[0] <= 4 for row in one for px in row), 'limit 1 kept the wrong lamp'
print(f'local lights: red lamp {red_lit} and blue lamp {blue_lit} pixels in the local-lighting buffer; limit 1 keeps one')

# Lights-gi step 16: with the world cache present, neither missing-cache line is logged (AC-9's negative).
assert 'cache missing' not in lamp_log and 'cache missing' not in final_log, lamp_log[-1500:]
# Every Lights and Gi key set but no Lights/Gi evidence token (only Shadows is requested).
no_token = dict(LocalLights=1, LocalLightLimit=64, EquipmentLights=1, AttachedLightShadows=1, AttachedShadowInner=50, PointShadows=1,
                PointShadowLimit=4, PointShadowDistance=48, PointShadowRefreshMs=0, PointShadowFacesPerFrame=1,
                PointShadowAdaptiveRefresh=1, ShadowRefreshCpuMs=2, GI=1, GIStrength=100, GIBrightness=100, GIChunkRadius=1,
                GIDistance=36, GIDynamicProbes=1, GIPrelitMix=50, GIPreserveRigidRoomLight=1, GIProbeAhead=1, GIProbeMoveStep=1,
                GIThreads=2, GIRays=64, GIBounces=2, GIFastBVH=1)
no_token_frame, no_token_log = run(3, quality=no_token, **lamp_options)
# Lights and Gi are accepted families: their keys take effect without a token, so the gates are open and the frame is not the plain one.
assert 'GATE evidence=Shadows accepted=' in no_token_log and 'Local lights' in no_token_log and 'GI' in no_token_log, no_token_log[-800:]
assert no_token_frame != plain and 'LOCALLIGHTS active' in no_token_log and 'WORLDLIGHTING' in no_token_log, no_token_log[-1500:]
# A flash record (kind 2, source id 0xfed...) draws as a LocalFlash batch and lights its receiver; D3D9's flash lights come from this
# batch alone (no particle lights exist on the layer, step 11).
catalogue_records = catalogue.read_bytes()
catalogue.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 1) + struct.pack('<8fQII', 24, 0, -4, .8, .8, .2, 1, 9, (0xfed << 52) | 1, 2, 32))
flash_frame, flash_log = run(3, catalogue_lamps=1, local_lighting_view=1, **lamp_options)
catalogue.write_bytes(catalogue_records)
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 wide=0 flash=1 ' in flash_log, flash_log[-1500:]
flash_lit = sum(max(px[:3]) > 4 for row in flash_frame for px in row)
assert 20 < flash_lit < W*H//3 and all(px[:3] == (0, 0, 0) for row in flash_frame[:SKY_ROWS] for px in row), flash_lit
print(f'lights: gated keys without a token change nothing; a flash batch lights {flash_lit} buffer pixels')

# Lights-gi step 9 Part B: the receiver marks (src/vklayer/receiver_marks.inl).
check_receiver_marks(run, manifest, original, lamp_options, W, H)

# The same authored catalog lights the atmosphere even with direct lamps off.
fog_options = dict(lamp_options, worldfog=1, fognoise=0, catalogue_lamps=0, haze_scene='catalogue-fog')
for medium, options in (('imported', fog_options),
                        ('regional', dict(fog_options, worldfog=0, regionalfog=1, haze_scene='catalogue-fog-regional'))):
    clear, _ = run(3, catalogue_fog=0, **options)
    glow, log = run(3, catalogue_fog=1, **options)
    assert f'CATALOGUEFOG active map=Kalimdor medium={medium}' in log, log[-2400:]
    assert 'LOCALLIGHTS' not in log
    changed = sum(p[2] > b[2] + 1 for row, control in zip(glow, clear) for p, b in zip(row, control))
    assert 20 < changed < W*H//3, (medium, changed)
    assert glow[H//2][W//2] == clear[H//2][W//2], f'{medium} lamp crossed foreground depth'
    assert all(p[3] == b[3] for row, control in zip(glow, clear) for p, b in zip(row, control))
    print(f'catalogue fog ({medium}): {changed} pixels lit behind foreground depth')

missing = dict(fog_options, haze_scene='catalogue-fog-no-terrain')
clear, _ = run(3, catalogue_fog=0, **missing)
glow, log = run(3, catalogue_fog=1, **missing)
assert glow == clear and 'CATALOGUEFOG active' not in log, 'lamp scattering used an unavailable terrain field'

clear, _ = run(3, quads=True, catalogue_fog=0, **fog_options)
glow, log = run(3, quads=True, catalogue_fog=1, **fog_options)
assert 'CATALOGUEFOG active' in log, log[-2400:]
# The transparent effect (left) keeps its own colour; liquid (right) writes depth, so the scattering reaches it.
assert all(g[:W//2] == c[:W//2] for g, c in zip(glow[SKY_ROWS:], clear[SKY_ROWS:])), 'lamp scattering covered transparent effects'
assert all(a[3] == b[3] for g, c in zip(glow, clear) for a, b in zip(g, c)), 'lamp scattering changed world alpha'

# Exercise the exact secondary, register storage and world-pass ownership path
# with one synthetic source and the shared Native lamp scattering shaders.
equipment_hash = 14695981039346656037
for byte in (shaders/'model.vert.spv').read_bytes():
    equipment_hash = ((equipment_hash ^ byte) * 1099511628211) & ((1 << 64) - 1)
equipment_options = dict(fog_options, equipment_fog_hash=f'{equipment_hash:016x}')
clear, _ = run(3, equipment_fog=0, equipment_fog_bank='valid', **equipment_options)
light, log = run(3, equipment_fog=1, equipment_fog_trace=1, equipment_fog_bank='valid', **equipment_options)
assert 'STOCKM2FOGLIGHT active map=Kalimdor medium=imported' in log, log[-2400:]
assert re.search(r'STOCKM2FOGLIGHT trace .*result=accepted binds=1 draws=1 direct=1 indirect=0 withoutJournal=0 .*reads=1 missing=0', log), log[-2400:]
assert 'LOCALLIGHTS' not in log and 'CATALOGUEFOG active' not in log
changed = sum(px[2] > base[2] + 1 for row, control in zip(light, clear) for px, base in zip(row, control))
assert 20 < changed < W*H//3, changed
assert light[H//2][W//2] == clear[H//2][W//2]
assert all(px[3] == base[3] for row, control in zip(light, clear) for px, base in zip(row, control))
for bank in ('invalid', 'unexecuted'):
    clear, _ = run(3, equipment_fog=0, equipment_fog_bank=bank, **equipment_options)
    dark, log = run(3, equipment_fog=1, equipment_fog_bank=bank, **equipment_options)
    assert dark == clear and 'STOCKM2FOGLIGHT active' not in log, bank
clear, _ = run(3, catalogue_fog=1, equipment_fog=0, equipment_fog_bank='duplicate', **equipment_options)
dark, log = run(3, catalogue_fog=1, equipment_fog=1, equipment_fog_bank='duplicate', **equipment_options)
assert dark == clear and 'STOCKM2FOGLIGHT active' not in log, log[-2400:]
print(f'stock M2 light fog: {changed} pixels lit. Invalid, unexecuted and already-authored sources were ignored')

# Lights-gi step 10: the same fixture bank lights the receiver through the direct pass with Fog off (lamp fog is a Fog-family
# feature and stays out). The extra frames give the equipment tracker's fade-in a running session.
equipment_lamp_options = dict(lamp_options, equipment_fog_hash=f'{equipment_hash:016x}', extra_frames=12)
((eq_off, eq_off_log), (eq_on, eq_log),
 (inv_clear, _), (inv_dark, inv_log),
 (unex_clear, _), (unex_dark, unex_log)) = run_parallel([
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
])
assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in eq_log and 'EQUIPMENTLIGHTS' not in eq_off_log, eq_log[-2400:]
assert 'STOCKM2FOGLIGHT' not in eq_log and 'CATALOGUEFOG active' not in eq_log
eq_lit = sum(px[2] > ref[2] + 4 for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
assert 20 < eq_lit < W*H//3, eq_lit
assert eq_on[:SKY_ROWS] == eq_off[:SKY_ROWS], 'equipment light lit the sky'
assert all(px[3] == ref[3] for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
for bank, clear, dark, log in (('invalid', inv_clear, inv_dark, inv_log),
                               ('unexecuted', unex_clear, unex_dark, unex_log)):
    assert dark == clear and 'EQUIPMENTLIGHTS' not in log, bank
print(f'equipment lights: {eq_lit} receiver pixels lit by one light bank with Fog off; invalid and unexecuted banks add none')

# The nearer blue source lights the receiver. Only the red lamp initially casts a shadow.
point_shadow_layer = out / 'catalogue-shadow/northlight'
point_shadow_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, point_shadow_layer / name)
point_shadow_cache = write_world_geometry([(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)],
                                          [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=point_shadow_layer.parent / 'world-cache')
point_shadow_tile = point_shadow_cache / 'Kalimdor/32_31.fg3'
copy2(point_shadow_cache / 'Kalimdor/32_32.fg3', point_shadow_tile)
(point_shadow_cache / 'lights/Kalimdor.fgl').write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 2) +
    struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 0) +
    struct.pack('<8fQII', 24, -12, -4, .95, 0, 0, 1, 9, 40, 3, 2))
point_shadow_options = dict(lamp_options, directory=point_shadow_layer, haze_scene='catalogue-point-shadow')
base, _ = run(3, catalogue_lamps=0, **point_shadow_options)
unshadowed, _ = run(3, catalogue_lamps=1, **point_shadow_options)
assert unshadowed != base and unshadowed[:SKY_ROWS] == base[:SKY_ROWS], 'the composite did not light the lamps'
shadowed, log = run(3, recreate=True, catalogue_lamps=1, catalogue_point_shadows=1,
                    catalogue_point_shadow='repeat', **point_shadow_options)
assert 'POINTSHADOW cubes ready slots=4' in log and 'POINTSHADOW refresh' in log, log[-2400:]
assert 'POINTSHADOW unavailable' not in log, log[-2400:]
assert log.count('CATALOGUEPOINTSHADOW caster cache ready map=Kalimdor id=40 triangles=2') >= 1, log[-2400:]
assert shadowed[:SKY_ROWS] == unshadowed[:SKY_ROWS] == base[:SKY_ROWS]
# A cube can only remove light: no pixel gets brighter than the unshadowed composite, and the occluder shades some of it.
assert all(s[i] <= u[i] + 2 for a, original in zip(shadowed, unshadowed) for s, u in zip(a, original) for i in range(3)), \
    'a shadowed lamp added light'
shaded = sum(any(s[i] < u[i] - 4 for i in range(3)) for a, original in zip(shadowed, unshadowed) for s, u in zip(a, original))
assert 20 < shaded < W*H//2, shaded
print(f'point shadow cubes: {shaded} receiver pixels shaded by the red lamp')
# Enable the blue shadow and add a second piece only its wider crop sees. The repeat fixture
# waits after each slot, while the normal path builds both crops from the same device cache.
lamp_file = point_shadow_cache / 'lights/Kalimdor.fgl'
original_lamps = lamp_file.read_bytes()
lamp_file.write_bytes(original_lamps[:16] + struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 2) + original_lamps[64:])
wide_tile = point_shadow_cache / 'Kalimdor/31_31.fg3'
write_world_geometry([(20, 0, -5), (20, 0.1, -5), (20, 0.1, -3), (20, 0, -3)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=point_shadow_cache,
                     tile='31_31', category=1, scene_hash='1' * 64)
both = dict(point_shadow_options, catalogue_lamps=1, catalogue_point_shadows=1)
serial, _ = run(3, catalogue_point_shadow='repeat', **both)
concurrent, worker_log = run(3, extra_frames=8, **both)
for source, triangles in ((30, 4), (40, 2)):
    assert f'caster cache ready map=Kalimdor id={source} triangles={triangles} ' in worker_log, worker_log[-2400:]
assert concurrent == serial, 'concurrent point-shadow crops changed the final frame'
unclipped, full_log = run(3, catalogue_point_shadow='unclipped', **both)
assert unclipped == serial, 'per-face clipping changed the lamp shadow'
def face_refs(text, source):
    return int(re.search(rf'caster cache ready map=Kalimdor id={source} .*?faceRefs=(\d+)', text).group(1))
for source, triangles in ((30, 4), (40, 2)):
    assert face_refs(worker_log, source) < face_refs(full_log, source) == triangles * 6
lamp_file.write_bytes(original_lamps)
wide_tile.unlink()
# The limit and the face budget: one slot still lights both lamps (the second stays unshadowed); one face per frame converges on later frames.
one, one_log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, point_shadow_limit=1, catalogue_point_shadow='repeat', **point_shadow_options)
assert 'POINTSHADOW cubes ready slots=1' in one_log, one_log[-2400:]
assert all(o[i] >= s[i] - 2 for a, original in zip(one, shadowed) for o, s in zip(a, original) for i in range(3)), 'one slot shaded more than two'
budget, log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='budget', **point_shadow_options)
assert budget == unshadowed and 'POINTSHADOW refresh' not in log, 'over-budget geometry reached the point cubes'
assert 'reason=triangle limit exceeded' in log, log[-2400:]
# PointShadowFacesPerFrame (quality key): a cold cube draws all six faces on its first refresh; with one face per frame the later
# refreshes of the same cube cycle one face each (the log line follows every change of slots and faces).
def point_refreshes(text):
    return [line.split('POINTSHADOW refresh map=Kalimdor ')[1] for line in text.splitlines() if 'POINTSHADOW refresh' in line]
cycle_options = dict(point_shadow_options, catalogue_lamps=1, point_shadows=1, point_shadow_slots=4, point_shadow_distance=48,
                     point_shadow_refresh_ms=0, extra_frames=10, quality={'WorldShadows': 1, 'ShadowStrength': 0})
_, six_log = run(3, point_shadow_faces_per_frame=6, **cycle_options)
_, cycle_log = run(3, point_shadow_faces_per_frame=1, **cycle_options)
assert point_refreshes(six_log) == ['slots=1 faces=6 limit=4'], six_log[-1500:]
assert point_refreshes(cycle_log) == ['slots=1 faces=6 limit=4', 'slots=1 faces=1 limit=4'], cycle_log[-1500:]
point_shadow_tile.unlink()
incomplete, log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='missing', **point_shadow_options)
assert incomplete == unshadowed and 'POINTSHADOW refresh' not in log, 'incomplete geometry reached the point cubes'
assert 'reason=missing required tiles' in log, log[-2400:]

# AttachedShadowInner (hundredths of a yard): a held light's own holder sits inside this radius and is not a caster. The equipment bank's
# light is at (24, -11, -4); a caster quad 0.6 yards in front of it shades the receiver unless the inner sphere covers it. The sphere only
# applies below the light's range (about 2 yards here), so 3 yards leaves the caster in.
write_world_geometry([(24.6, -11.6, -4.6), (24.6, -10.4, -4.6), (24.6, -10.4, -3.4), (24.6, -11.6, -3.4)], [(0, 1, 2, 0), (0, 2, 3, 0)],
                     cache_root=point_shadow_cache)
for tile in ('31_31', '31_32', '32_31', '32_33', '33_31', '33_32', '33_33', '31_33'):
    copy2(point_shadow_cache / 'Kalimdor/32_32.fg3', point_shadow_cache / f'Kalimdor/{tile}.fg3')
(point_shadow_cache / 'lights/Kalimdor.fgl').write_bytes(struct.pack('<4s3I', b'FGL1', 2, 48, 0))
attached_options = dict(point_shadow_options, catalogue_lamps=1, equipment_lights=1, equipment_fog_hash=f'{equipment_hash:016x}',
                        equipment_fog_bank='valid', extra_frames=14, catalogue_point_shadow='wait', point_shadows=1,
                        point_shadow_slots=4, point_shadow_distance=48, quality={'WorldShadows': 1, 'ShadowStrength': 0})
((held_plain, _), (held_cast, held_log), (held_inner, _), (held_wide, _)) = run_parallel([
    (3, dict(attached_light_shadows=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=150, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=300, **attached_options)),
])
assert 'POINTSHADOW refresh map=Kalimdor slots=1' in held_log, held_log[-1500:]
held_shaded = sum(any(px[i] < ref[i] - 4 for i in range(3)) for row, control in zip(held_cast, held_plain) for px, ref in zip(row, control))
assert held_shaded > 100, f'the attached light cast no shadow: {held_shaded}'
assert held_inner == held_plain, 'a caster inside AttachedShadowInner still shaded the receiver'
assert held_wide == held_cast, 'AttachedShadowInner at or past the light range changed the shadow'
print(f'attached light: {held_shaded} receiver pixels shaded by a caster; the inner sphere removes it')
check_lamp_shadows(run, write_world_geometry, fixture_dir, out)

# The reflector is offscreen and present only in the world cache. The GPU sees
# its bounced light through the CPU-solved probes surrounding the receiver.
write_probe_reflector()
probe_options = dict(directory=fixture_dir, haze_scene='local-probe-gi', ao_strength=0, haze=0,
                     static_shadows=0, catalogue_lamps=0)
clear, clear_log = run(3, probe_gi=0, **probe_options)
lit, probe_log = run(3, probe_gi=1, **probe_options)
assert 'LOCALPROBEGI active' not in clear_log
assert re.search(r'LOCALPROBEGI active map=Kalimdor n=\d+ valid=[1-9]\d* ', probe_log), probe_log[-2000:]
assert 'geometry missing' not in probe_log, probe_log[-2000:]   # AC-9's negative: the cache exists
changed = sum(px[2] > ref[2] + 3 for row, control in zip(lit, clear) for px, ref in zip(row, control))
assert 20 < changed < W*H, f'local probe GI changed {changed} receiver pixels'
assert lit[:SKY_ROWS] == clear[:SKY_ROWS], 'local probe GI applied to the sky'
assert all(px[3] == ref[3] for row, control in zip(lit, clear) for px, ref in zip(row, control))
print(f'local probe GI: {changed} receiver pixels lit by a cached offscreen reflector')

# The unpulsed catalogue source is behind the camera. Its influence sphere
# reaches the offscreen reflector and ends before the visible receiver.
write_probe_lamp()
point_options = dict(probe_options, catalogue_lamps=1)
direct_only, _ = run(3, probe_gi=0, **point_options)
assert direct_only == clear, 'direct catalogue lighting reached the visible receiver'
point_bounce, point_log = run(3, probe_gi=1, **point_options)
assert 'LOCALPROBEGI catalogue bounce map=Kalimdor points=1' in point_log, point_log[-2000:]
changed = sum(px[1] > ref[1] + 3 for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
assert changed > 20, f'catalogue lamp bounce changed {changed} receiver pixels'
assert point_bounce[:SKY_ROWS] == lit[:SKY_ROWS], 'catalogue bounce lit the sky'
assert all(px[3] == ref[3] for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
print(f'local probe GI catalogue bounce: {changed} receiver pixels lit by the offscreen lamp')
# D3D9 has no night or outdoor gate on GI; its strength is the only control. Zero removes the bounce, a larger value brightens it.
off, off_log = run(3, probe_gi=1, probe_gi_strength=0, **probe_options)
assert 'LOCALPROBEGI active' not in off_log and off == clear, 'GIStrength=0 left probe GI on'
strong, _ = run(3, probe_gi=1, probe_gi_strength=200, **probe_options)
gain = sum(px[2] > ref[2] + 3 for row, control in zip(strong, lit) for px, ref in zip(row, control))
assert gain > 20, f'a stronger GI brightened {gain} receiver pixels'

# Lights-gi step 15: dynamic probes. An actor draw's palette root becomes a box in the probe solver's scene (the log line follows the
# change from none to some); the key off sends none. The fixture's actor stands next to the camera, far from the receiver, so the frame
# itself is not asserted to change.
dyn_options = dict(directory=fixture_dir, haze_scene='static-sun-actor', ao_strength=0, haze=0, static_shadows=0, extra_frames=60)
# Lights-gi step 16 (AC-9): no world cache beside the layer. Each missing-cache line is logged once for the map, though the lamp load runs
# on every region reload and probe GI retries every 3 seconds (75 frames 50 ms apart cover more than one retry).
no_cache_layer = out / 'no-cache/northlight'
no_cache_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, no_cache_layer / name)
((_, dyn_off_log), (_, dyn_on_log), (_, no_cache_log)) = run_parallel([
    (3, dict(probe_gi=1, gi_dynamic_probes=0, **dyn_options)),
    (3, dict(probe_gi=1, gi_dynamic_probes=1, **dyn_options)),
    (3, dict(catalogue_lamps=1, probe_gi=1, extra_frames=75, **dict(lamp_options, directory=no_cache_layer))),
])
assert 'LOCALPROBEGI active map=Kalimdor' in dyn_off_log and 'LOCALPROBEGI active map=Kalimdor' in dyn_on_log, dyn_on_log[-1500:]
assert 'LOCALPROBEGI actors' not in dyn_off_log, dyn_off_log[-1500:]
assert 'LOCALPROBEGI actors map=Kalimdor count=1' in dyn_on_log, dyn_on_log[-1500:]
assert no_cache_log.count('LOCALLIGHTS cache missing map=Kalimdor') == 1, no_cache_log[-1500:]
assert no_cache_log.count('LOCALPROBEGI geometry missing map=Kalimdor') == 1, no_cache_log[-1500:]
print('missing world cache: one LOCALLIGHTS and one LOCALPROBEGI line for the map')

# Lights-gi step 16 (AC-6): with both gates off the output equals the build from before the Lights/Gi split.
check_gates_off(run, write_world_geometry, fixture_dir)

vk_validation.check_logs(validation_logs)
