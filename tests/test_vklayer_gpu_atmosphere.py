#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py
"""Vulkan haze, fog, regional appearance and sky."""
from shutil import copy2
import shutil
import struct

from vklayer_gpu_harness import (BOX, H, SKY_ROWS, W, fixture_dir, layer, out, run, run_parallel,
                                 shaders, write_probe_lamp, write_probe_reflector, write_world_geometry,
                                 validation_logs, vk_validation)
from vklayer_sky_gpu import check_sky_gpu  # noqa: E402
from vklayer_fog_gpu import check_fog_gpu, check_spell_fog_gpu, check_spell_fog_rows, check_spell_fog_composite, check_spell_fog_flame  # noqa: E402

# The same Native additive fog math runs at the draw position. A later opaque
# draw in the same secondary still replaces its pixels, and an earlier depth
# writer still rejects covered particles.
layer.compile_spell_fog(layer.glslang(None), shaders, fixture=True)
spell_clear, _ = run(0, spell_fog='off')
spell_fogged, _ = run(0, spell_fog='on')
render_y = H//2
assert spell_clear[render_y][W*3//4][2] > spell_fogged[render_y][W*3//4][2] + 20
assert spell_clear[render_y][W//2] == spell_fogged[render_y][W//2], 'fogged draw crossed opaque depth'
assert spell_clear[render_y][W*3//16] == spell_fogged[render_y][W*3//16], 'fogged draw crossed the later opaque receiver'
assert all(a[3] == b[3] for row, control in zip(spell_fogged, spell_clear) for a, b in zip(row, control))

def haze_frame(pose='level', strength=100, quads=False, **options):
    return run(3, directory=fixture_dir, haze_scene=pose, ao_strength=0, haze=strength, quads=quads, **options)[0]


base = haze_frame(strength=0)
hazed = haze_frame()
ground = hazed[H - 10][W // 2]
assert ground[0] > ground[1] > ground[2] and ground[2] < 200, ground
assert hazed[H // 2][W // 2] == base[H // 2][W // 2], 'haze reached the near box'
assert hazed[5][W // 2][2] > ground[2] + 35, ('the distant sky band ignores world elevation', hazed[5][W // 2], ground, base[5][W // 2], base[H - 10][W // 2])
assert all(p[3] == b[3] == 96 for row, src in zip(hazed, base) for p, b in zip(row, src)), 'haze changed world alpha'
rolled = haze_frame('roll')
assert rolled[H // 2][W - 15][2] > rolled[H // 2][15][2] + 35, 'the haze band did not roll with the camera'
for missing in ('no-camera', 'no-sky', 'stale-rows'):
    assert haze_frame(missing) == base, f'haze used invalid frame inputs: {missing}'
masked, clear = haze_frame(quads=True), haze_frame(strength=0, quads=True)
assert masked[H - 10][W // 8] == clear[H - 10][W // 8], 'haze tinted a transparent effect'
# Liquid writes its own depth, so it is hazed like the world behind it (it used to stay bright through the haze).
assert masked[H - 10][7 * W // 8][:3] != clear[H - 10][7 * W // 8][:3] and masked[H - 10][7 * W // 8][3] == clear[H - 10][7 * W // 8][3], 'haze skipped liquid'
assert masked[SKY_ROWS - 2][W // 2] == hazed[SKY_ROWS - 2][W // 2]
assert masked[SKY_ROWS - 2][W // 2] != clear[SKY_ROWS - 2][W // 2], 'haze did not execute alongside the masks'
assert haze_frame(quads=True, masks=0) == clear, 'haze ran without mask evidence'
assert haze_frame(hazeterrain=0)[H - 10][W // 2] == base[H - 10][W // 2]
assert haze_frame(hazeterrain=0)[5][W // 2] == hazed[5][W // 2]
assert haze_frame('haze-ramp', hazestart=95)[H - 10][W // 2][0] > haze_frame('haze-ramp')[H - 10][W // 2][0]
assert haze_frame(hazeband=15)[5][W // 2][0] < hazed[5][W // 2][0]
solar = haze_frame('haze-solar')
assert haze_frame('haze-solar', hazesolar=0) == hazed, 'disabled solar lift changed haze'
solar_row = H - 10
lift_toward = solar[solar_row][-8][0] - hazed[solar_row][-8][0]
lift_away = solar[solar_row][1][0] - hazed[solar_row][1][0]
assert lift_toward > lift_away + 3, 'solar lift missed the sun azimuth'
edge = haze_frame('haze-edge')
assert haze_frame('haze-edge', hazeedge=0) == hazed
assert edge[SKY_ROWS - 2][W // 2][0] > hazed[SKY_ROWS - 2][W // 2][0], 'the terrain horizon did not lower the haze band'
wet_haze = haze_frame('rain-haze', rainfog=2)
assert haze_frame('rain-haze', rainfog=0) == hazed
assert wet_haze[H - 10][W // 2][0] < ground[0], 'rain did not increase haze optical depth'
assert all(a[3] == b[3] == 96 for first, second in zip(wet_haze, hazed) for a, b in zip(first, second))

# Shared volume and depth-aware upsample, with both transparent classes protected.
def fog_frame(pose='level', enabled=1, **options):
    return run(3, directory=fixture_dir, haze_scene=pose, ao_strength=0, haze=0, worldfog=enabled, **options)


# Use the actual 0..0.94 geometry viewport and the separate horizon viewport.
# This also exercises profile selection and the exclusion of conventional haze.
ridge, ridge_log = fog_frame('night-ridge', celestialeffects=1, celestialstyle=1)
control, _ = fog_frame('night-ridge', celestialeffects=1, celestialstyle=0)
assert 'WORLDFOG active' in ridge_log and 'HORIZONHAZE active' not in ridge_log
land, seam, mountain, rim = (ridge[H // 2][i * W // 8] for i in (1, 3, 5, 7))
assert all(abs(a - b) <= 4 for a, b in zip(land, seam)) and land[1] + 8 < mountain[1] and rim[1] > land[1], (land, seam, mountain, rim)
assert land != control[H // 2][W // 8] and ridge[5] == control[5]
assert all(p[3] == 96 for row in ridge for p in row)

unfogged, clear_log = fog_frame(enabled=0)
fogged, fog_log = fog_frame()
assert 'WORLDFOG active' in fog_log and 'WORLDFOG active' not in clear_log
assert 'WORLDFOG depth filter active' in fog_log and 'WORLDFOG depth filter active' not in clear_log
curve_frame, curve_log = fog_frame(spell_fog_curve=1)
assert curve_frame == fogged, 'the diagnostic curve changed the normal world frame'
assert 'SPELLFOG curve recorded' in curve_log and 'texels=64 terrain=0 noise=0 consumer=disabled' in curve_log
curve, curve_view_log = fog_frame(spell_fog_curve=2)
assert 'spell fog curve alpha' in curve_view_log
opacity = [pixel[0] for pixel in curve[H//2]]
assert opacity[0] == 0 and opacity[-1] >= 250
assert all(a <= b for a, b in zip(opacity, opacity[1:])), 'opacity decreased with distance'
assert len({value for value in opacity if 0 < value < 250}) >= 8, 'opacity did not resolve a ramp'
assert all(a[3] == b[3] for row, control in zip(curve, fogged) for a, b in zip(row, control))

# The proof uses the actual mixed secondary. Its late opaque clear covers the
# mode-4 diagnostic paint only when the early curve's draw ran before it.
early_options = dict(spell_fog='off', fogterrain=1, fognoise=1)
mixed_base, _ = fog_frame('noise-terrain', **early_options)
mixed_early, early_log = fog_frame('noise-terrain', spell_fog_curve=3, recreate=True, **early_options)
assert mixed_early == mixed_base, 'early diagnostic changed the original mixed world outputs'
assert 'SPELLFOG early curve recorded' in early_log and 'texels=64 terrain=1 noise=1 consumer=disabled' in early_log, [l for l in early_log.splitlines() if 'SPELLFOG' in l or 'WORLDFOG' in l or 'FOGFROXELS' in l][-12:]
mixed_paint, _ = fog_frame('noise-terrain', spell_fog_curve=4, **early_options)
assert mixed_paint[H//2][3*W//16] == mixed_base[H//2][3*W//16], 'early view covered the later opaque draw'
assert mixed_paint[H//2][7*W//8] != mixed_base[H//2][7*W//8], 'curve was not readable before the mixed secondary'
assert all(a[3] == b[3] for row, control in zip(mixed_paint, mixed_base) for a, b in zip(row, control))
_early_skip_cases = (
    ('level', early_options, 'current terrain field unavailable'),
    ('spell-fog-stale-frame', early_options, 'owning stock frame unavailable'),
    ('spell-fog-stale-secondary', early_options, 'secondary belongs to another stock frame'),
    ('stale-rows', early_options, 'current camera or opaque register evidence unavailable'),
    ('spell-fog-no-resume', early_options, 'no compatible LOAD render pass'),
    ('static-sun-fog', dict(early_options, fogterrain=0, static_shadows=125, godrays=1),
     'atmosphere may use later static sun shadows'),
)
_early_skip_res = run_parallel([
    item for pose, options, _ in _early_skip_cases for item in (
        (fog_frame, (pose,), options),
        (fog_frame, (pose,), dict(options, spell_fog_curve=4)),
    )
])
for idx, (pose, options, reason) in enumerate(_early_skip_cases):
    baseline, _ = _early_skip_res[idx * 2]
    fallback, log = _early_skip_res[idx * 2 + 1]
    assert fallback == baseline and f'SPELLFOG early curve skipped: {reason}' in log, log[-2400:]

check_spell_fog_gpu(out, shaders, fog_frame, W, H)
check_spell_fog_rows(fog_frame, W, H)
check_spell_fog_composite(fog_frame, W, H)
check_spell_fog_flame(fog_frame, W, H)

# Use the Native shader and parser with authored, distinct map and ADT grades.
appearance_layer = out / 'regional-appearance' / 'northlight'
appearance_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, appearance_layer / name)


def appearance_frame(hour, enabled=True, pose='level', **options):
    return run(3, directory=appearance_layer, haze_scene=pose, ao_strength=0, haze=0, worldfog=0,
               regional_appearance=int(enabled), regional_appearance_hour=hour, **options)


# The grades file belongs to this section: a copy left by an earlier run would make the 'missing file' control below active.
# The fog zone cache written by the zone tests below does the same: zone 717 would win over the default grade.
(appearance_layer.parent / 'celestial-profiles.ini').unlink(missing_ok=True)
shutil.rmtree(appearance_layer.parent / 'world-cache', ignore_errors=True)
appearance_base, _ = appearance_frame(12, False)
missing_appearance, missing_log = appearance_frame(12)
assert missing_appearance == appearance_base and 'REGIONALAPPEARANCE active' not in missing_log
appearance_ini = appearance_layer.parent / 'celestial-profiles.ini'
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    'day_red_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    'dusk_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    'dusk_red_curve = straight\ndusk_blue_curve = straight\n'
    'night_blue_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    '[Kalimdor:717]\nday_red_curve = straight\nday_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n',
    encoding='ascii')
sample_x, sample_y = W // 8, H // 8
stops = []
for hour, channel, weights in ((12, 2, '1.000/0.000/0.000'), (19.75, 1, '0.000/1.000/0.000'), (23, 0, '0.000/0.000/1.000')):
    graded, appearance_log = appearance_frame(hour, recreate=(hour == 12))
    expected, actual = appearance_base[sample_y][sample_x], graded[sample_y][sample_x]
    assert actual[channel] < expected[channel] - 25
    assert all(abs(a - b) <= 1 for index, (a, b) in enumerate(zip(actual, expected)) if index != channel)
    assert all(a[3] == b[3] for row, control in zip(graded, appearance_base) for a, b in zip(row, control))
    assert f'zone=0 frame=1 weights={weights}' in appearance_log, appearance_log[-1800:]
    stops.append(actual)
blended, blend_log = appearance_frame(7)
assert 'zone=0 frame=1 weights=0.500/0.500/0.000' in blend_log, blend_log[-1800:]
assert all(abs(actual - (day + dusk) / 2) <= 1 for actual, day, dusk in zip(blended[sample_y][sample_x], stops[0], stops[1]))

zone_path = appearance_layer.parent / 'world-cache' / 'fog' / 'Kalimdor'
zone_path.mkdir(parents=True, exist_ok=True)
for y in (31, 32):
    for x in (31, 32):
        (zone_path / f'{x}_{y}.frf').write_bytes(struct.pack('<262I', 0x31465246, 1, x, y, 0, 0, *([717] * 256)))
adt_grade, adt_log = appearance_frame(12)
expected, actual = appearance_base[sample_y][sample_x], adt_grade[sample_y][sample_x]
assert actual[1] < expected[1] - 25 and abs(actual[2] - expected[2]) <= 1
assert 'REGIONALAPPEARANCE active map=Kalimdor zone=717 frame=1 weights=1.000/0.000/0.000' in adt_log, adt_log[-1800:]
for options in (dict(pose='indoors'), dict(regional_appearance_reusable=1)):
    graded_every, appearance_log = appearance_frame(12, **options)
    assert graded_every == adt_grade and 'REGIONALAPPEARANCE active' in appearance_log, appearance_log[-1800:]

# Per-zone day_curve and tone_curve_strength edits change output pixels.
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    '[Kalimdor:717]\ntone_curve_strength = 0.5\n'
    'day_curve = 0.25,0.10 0.5,0.22 0.75,0.52\n',
    encoding='ascii')
edited_grade, edited_log = appearance_frame(12)
assert 'REGIONALAPPEARANCE active map=Kalimdor zone=717' in edited_log, edited_log[-1800:]
assert edited_grade[sample_y][sample_x][:3] != appearance_base[sample_y][sample_x][:3]
assert edited_grade[sample_y][sample_x][:3] != adt_grade[sample_y][sample_x][:3]

# [Appearance] Palette selects an appearance-presets/<Name>.ini look.
presets_dir = appearance_layer.parent / 'appearance-presets'
presets_dir.mkdir(parents=True, exist_ok=True)
(presets_dir / 'WarmTest.ini').write_text(
    '[default]\ntone_curve_strength = 1\n'
    'day_blue_curve = 0.25,0.10 0.5,0.20 0.75,0.50\n',
    encoding='ascii')
appearance_ini.write_text('[Appearance]\nPalette = WarmTest\n[default]\n', encoding='ascii')
palette_grade, palette_log = appearance_frame(12)
expected, actual = appearance_base[sample_y][sample_x], palette_grade[sample_y][sample_x]
assert 'REGIONALAPPEARANCE active' in palette_log, palette_log[-1800:]
assert actual[0] < expected[0] - 25 and abs(actual[1] - expected[1]) <= 1 and abs(actual[2] - expected[2]) <= 1
shutil.rmtree(presets_dir, ignore_errors=True)

# World names stay ungraded even when Regional Appearance is the only active effect.
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    'day_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n',
    encoding='ascii')
name_pixels = [(x, y) for y in range(76, 100) for x in range(98, 118)]
named_base, _ = appearance_frame(12, False, name_mask=True, quads=True, quality={'NameMask': 1})
named_graded, named_log = appearance_frame(12, True, name_mask=True, quads=True, quality={'NameMask': 1})
assert 'REGIONALAPPEARANCE active' in named_log and 'NAMEMASK active path=matched' in named_log, named_log[-1800:]
assert named_graded[sample_y][sample_x][1] < named_base[sample_y][sample_x][1] - 25
assert all(named_graded[y][x] == named_base[y][x] for x, y in name_pixels), 'Regional Appearance graded name-masked pixels'
print('Regional appearance: live SkyFrame day/dusk/night curves, map/ADT, Palette, indoors/reusable and NameMask verified')

assert fogged[H - 10][W // 2][2] < unfogged[H - 10][W // 2][2] - 10, 'volume missed distant geometry'
assert fogged[H // 2][BOX[0]] == unfogged[H // 2][BOX[0]], 'volume crossed a foreground depth discontinuity'
assert all(p[3] == b[3] == 96 for row, src in zip(fogged, unfogged) for p, b in zip(row, src)), 'volume changed world alpha'
masked_fog, _ = fog_frame(quads=True)
masked_clear, _ = fog_frame(enabled=0, quads=True)
assert masked_fog[H - 10][W // 8] == masked_clear[H - 10][W // 8], 'volume tinted transparent effects'
assert masked_fog[H - 10][7 * W // 8][:3] != masked_clear[H - 10][7 * W // 8][:3], 'volume skipped liquid'
assert masked_fog[H - 10][7 * W // 8][3] == masked_clear[H - 10][7 * W // 8][3], 'volume changed liquid alpha'
assert masked_fog[5][W // 2] != masked_clear[5][W // 2], 'volume did not render alongside the masks'
# A partly covered effect pixel keeps the fog of the share it does not cover (the soft edge of a glow sprite),
# less than uncovered ground gets and none where the effect is opaque.
soft = dict(test_env={'NORTHLIGHT_TEST_EFFECT_ALPHA': '0.25'})
soft_fog, _ = fog_frame(quads=True, **soft)
soft_clear, _ = fog_frame(enabled=0, quads=True, **soft)
fog_shift = lambda fog, clear, x: sum(abs(a - b) for a, b in zip(fog[H - 10][x][:3], clear[H - 10][x][:3]))
assert 0 < fog_shift(soft_fog, soft_clear, W // 8) < fog_shift(fogged, unfogged, W // 8), ('a partly covered effect pixel got no fog or all of it', fog_shift(soft_fog, soft_clear, W // 8), fog_shift(fogged, unfogged, W // 8), soft_fog[H - 10][W // 8], soft_clear[H - 10][W // 8], fogged[H - 10][W // 8], unfogged[H - 10][W // 8])
assert soft_fog[H - 10][7 * W // 8] == masked_fog[H - 10][7 * W // 8], 'the effect alpha changed the water side'
for unavailable in ('no-camera', 'no-sky', 'indoors', 'no-profile', 'stale-rows'):
    assert fog_frame(unavailable)[0] == unfogged, f'volume used invalid frame inputs: {unavailable}'
assert fog_frame(quads=True, masks=0)[0] == masked_clear, 'volume ran without mask evidence'

# Two sightlines at the same depth cross terrain at different elevations.
terrain, terrain_log = fog_frame('terrain', recreate=True)
scalar, scalar_log = fog_frame('terrain', fogterrain=0)
assert 'WORLDFOG terrain active' in terrain_log and 'WORLDFOG terrain active' not in scalar_log
assert 'WORLDFOG active' in scalar_log, 'disabling terrain also disabled the volume'
left, right = W // 4 - 1, 3 * W // 4
assert scalar[52][left] == scalar[52][right], 'control rays have different optical depth'
assert terrain[52][left][2] > terrain[52][right][2] + 10, 'equal scene depths ignored the ground elevation'
assert terrain[52][right] == scalar[52][right], 'flat ground changed the volume'
assert terrain[H // 2][BOX[0]] == scalar[H // 2][BOX[0]], 'terrain spilled across foreground depth'

# Two fixed animation times with identical camera, authored profile and depth.
smooth, smooth_log = fog_frame('noise', fognoise=0)
noise, noise_log = fog_frame('noise', recreate=True)
later, later_log = fog_frame('noise-later')
assert 'WORLDFOG active' in smooth_log and 'WORLDFOG noise active' not in smooth_log
assert 'WORLDFOG noise active' in noise_log and 'WORLDFOG noise volume resident' in noise_log
assert 'WORLDFOG noise active' in later_log and 'seconds=12.000' in later_log
assert sum(a != b for row, other in zip(noise, smooth) for a, b in zip(row, other)) > W * H // 16
assert sum(a != b for row, other in zip(noise, later) for a, b in zip(row, other)) > W * H // 16
assert noise[H // 2][BOX[0]] == later[H // 2][BOX[0]] == smooth[H // 2][BOX[0]]
assert all(a[3] == b[3] == 96 for row, other in zip(noise, later) for a, b in zip(row, other))
terrain_noise, combined_log = fog_frame('noise-terrain')
assert 'WORLDFOG terrain active' in combined_log and 'WORLDFOG noise active' in combined_log
assert terrain_noise != fog_frame('noise-terrain', fognoise=0)[0], 'the terrain shader skipped authored noise'

# Regional fog consumes the cached density independently of the imported volume.
regional, regional_log = fog_frame('regional', enabled=0, regionalfog=1)
regional_off, _ = fog_frame('regional', enabled=0)
assert 'REGIONALFOG active' in regional_log and 'WORLDFOG active' not in regional_log
assert regional[52][left][2] < regional_off[52][left][2] - 10
assert regional[H // 2][BOX[0]] == regional_off[H // 2][BOX[0]]
assert all(a[3] == b[3] == 96 for row, other in zip(regional, regional_off) for a, b in zip(row, other))
wet_regional, log = fog_frame('rain-regional', enabled=0, regionalfog=1, rainfog=2)
assert 'RAINFOG active' in log and wet_regional[52][left][2] < regional[52][left][2]
assert fog_frame('rain-regional', enabled=0, regionalfog=1, rainfog=0)[0] == regional
assert fog_frame('level', enabled=0, regionalfog=1)[0] == regional_off, 'regional fog ran without cached terrain'
_, selected = fog_frame('regional', regionalfog=1)
assert 'WORLDFOG active' in selected and 'REGIONALFOG active' not in selected, 'regional fog stacked with imported fog'

cloud_options = dict(enabled=0, fogclouds=1, fogclouddensity=200, rainfog=2)
clouds, log = fog_frame('rain-clouds', **cloud_options)
clear_clouds, _ = fog_frame('rain-clouds', enabled=0)
moving_clouds, later_log = fog_frame('rain-clouds-later', **cloud_options)
assert 'FOGCLOUDS active' in log and 'FOGCLOUDS active' in later_log
assert sum(a != b for line, other in zip(clouds, clear_clouds) for a, b in zip(line, other)) > W * H // 16
assert clouds != moving_clouds, 'advancing the wind left fog banks at the same positions'
assert clouds[H // 2][W // 2] == clear_clouds[H // 2][W // 2], 'fog banks crossed the foreground receiver'
assert all(a[3] == b[3] == 96 for first, second in zip(clouds, moving_clouds) for a, b in zip(first, second))
assert fog_frame('rain-clouds', enabled=0, fogclouds=1, fogclouddensity=0)[0] == clear_clouds
# Fog banks draw over the imported atmosphere, regional fog does not.
imported_only, _ = fog_frame('rain-clouds', fogclouds=0, regionalfog=1, rainfog=2)
imported_clouds, imported_log = fog_frame('rain-clouds', fogclouds=1, fogclouddensity=200, regionalfog=1, rainfog=2)
assert 'WORLDFOG active' in imported_log and 'FOGCLOUDS active' in imported_log, 'the imported atmosphere suppressed the fog banks'
assert 'REGIONALFOG active' not in imported_log, 'regional fog stacked with imported fog'
assert sum(a != b for line, other in zip(imported_clouds, imported_only) for a, b in zip(line, other)) > W * H // 16
assert fog_frame('rain-clouds', fogclouds=1, fogclouddensity=0, regionalfog=1, rainfog=2)[0] == imported_only

# The independent sky-cloud pass shades clear-sky depth with the D3D11 atlas.
sky_options = dict(enabled=0, skyclouds=1, skycloudcoverage=100)
cloud_sky, sky_log = fog_frame('sky-clouds', **sky_options)
moving_sky, _ = fog_frame('sky-clouds-later', **sky_options)
bare_sky, _ = fog_frame('sky-clouds', enabled=0)
covered_sky, _ = fog_frame('sky-clouds-covered', quads=True, **sky_options)
cover_control, _ = fog_frame('sky-clouds-covered', quads=True, enabled=0)
assert 'SKYCLOUDS active map=Kalimdor coverage=100 style=Default' in sky_log
assert sum(a != b for line, bare in zip(cloud_sky[:SKY_ROWS], bare_sky) for a, b in zip(line, bare)) > W
assert cloud_sky[SKY_ROWS:] == bare_sky[SKY_ROWS:], 'sky clouds changed an opaque receiver'
assert cloud_sky != moving_sky and all(a[3] == b[3] == 96 for first, second in zip(cloud_sky, moving_sky)
                                      for a, b in zip(first, second))
for x in (10, W - 11):
    assert cloud_sky[10][x] != bare_sky[10][x] and covered_sky[10][x] == cover_control[10][x], x
assert covered_sky[10][W//2] == cloud_sky[10][W//2] != cover_control[10][W//2]
assert fog_frame('sky-clouds', enabled=0, skyclouds=1, skycloudcoverage=0)[0] == bare_sky
assert fog_frame('sky-clouds', masks=0, **sky_options)[0] == bare_sky
assert fog_frame('indoors', **sky_options)[0] == bare_sky

volume_options = dict(sky_options, skycloudvolume=1)
authored_options = dict(volume_options, skycloudcoverage=32)
((volume_sky, volume_log), (volume_later, _), (volume_covered, _),
 (fallback, fallback_log), (no_source_missing, no_source_missing_log), (no_source_stale, no_source_stale_log),
 (blue, clear_weather_log), (red, _), (overcast, overcast_log)) = run_parallel([
    (fog_frame, ('sky-clouds',), volume_options),
    (fog_frame, ('sky-clouds-later',), volume_options),
    (fog_frame, ('sky-clouds-covered',), dict(volume_options, quads=True)),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_volume_unavailable=1)),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='missing')),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='stale')),
    (fog_frame, ('sky-clouds',), authored_options),
    (fog_frame, ('sky-clouds',), dict(authored_options, skycloud_source='red')),
    (fog_frame, ('sky-clouds',), dict(authored_options, skycloud_source='rain')),
])
assert 'SKYCLOUDS volumetric active shape=64 detail=32' in volume_log
assert sum(a != b for line, bare in zip(volume_sky[:SKY_ROWS], bare_sky) for a, b in zip(line, bare)) > W
assert volume_sky != volume_later and volume_sky != cloud_sky
assert volume_sky[SKY_ROWS:] == bare_sky[SKY_ROWS:], 'volumetric clouds changed opaque pixels'
assert all(a[3] == b[3] == 96 for first, second in zip(volume_sky, volume_later) for a, b in zip(first, second))
for x in (10, W - 11):
    assert volume_covered[10][x] == cover_control[10][x], x
assert fallback == cloud_sky and 'SKYCLOUDS volumetric active' not in fallback_log
for source, no_source, no_source_log in (('missing', no_source_missing, no_source_missing_log),
                                         ('stale', no_source_stale, no_source_stale_log)):
    assert no_source == cloud_sky and 'SKYCLOUDS volumetric active' not in no_source_log, source
assert 'authored=1 weather=none cover=0.5625' in clear_weather_log
assert 'authored=1 weather=rain cover=0.8125' in overcast_log
assert blue != overcast and red != blue
assert sum(red[y][x][2] for y in range(SKY_ROWS) for x in range(W)) > sum(blue[y][x][2] for y in range(SKY_ROWS) for x in range(W))
assert red[SKY_ROWS:] == blue[SKY_ROWS:] == overcast[SKY_ROWS:] == bare_sky[SKY_ROWS:]

# World fog covers the clouds, so it lowers the contrast between two cloud colours. The thin fog leaves some of it.
thin_fog = dict(enabled=1, sun_fog_density=.0005)
((fogged_blue, fogged_log), (fogged_red, _), (fogged_bare, _), (clear_red, _)) = run_parallel([
    (fog_frame, ('sky-clouds',), volume_options | thin_fog),
    (fog_frame, ('sky-clouds',), volume_options | thin_fog | {'skycloud_source': 'red'}),
    (fog_frame, ('sky-clouds',), thin_fog),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='red')),
])


def sky_contrast(first, second):
    return sum(abs(a - b) for line, other in zip(first[:SKY_ROWS], second) for p, q in zip(line, other)
               for a, b in zip(p[:3], q))


assert 'WORLDFOG active' in fogged_log and 'SKYCLOUDS volumetric active' in fogged_log
assert sky_contrast(fogged_bare, bare_sky) > W * SKY_ROWS, 'the fixture fog does not reach the sky'
clear_contrast, fogged_contrast = sky_contrast(clear_red, volume_sky), sky_contrast(fogged_red, fogged_blue)
assert 0 < fogged_contrast < clear_contrast * .9, ('world fog does not cover the clouds', fogged_contrast, clear_contrast)

# Test the shared solar shaders on both sides of the clear-sky depth boundary.
sun_art = fixture_dir.parent / 'world-cache' / 'celestial' / 'sun.fct'
sun_art.parent.mkdir(parents=True, exist_ok=True)
sun_rgba = bytes(value for y in range(32) for x in range(32) for value in
                 (255, 245, 210, 255 if (2*x + 1 - 32)**2 + (2*y + 1 - 32)**2 <= 28**2 else 0))
sun_art.write_bytes(struct.pack('<4sIII', b'FCT1', 1, 32, 32) + sun_rgba)
((solar_off, _), (solar_on, solar_log), (occluded, _), (occluded_off, _), (solar_unmasked, _)) = run_parallel([
    (fog_frame, ('solar-clear',), dict(enabled=0)),
    (fog_frame, ('solar-clear',), dict(enabled=0, celestialeffects=1)),
    (fog_frame, ('solar-occluded',), dict(enabled=0, celestialeffects=1)),
    (fog_frame, ('solar-occluded',), dict(enabled=0)),
    (fog_frame, ('solar-clear',), dict(masks=0, enabled=0, celestialeffects=1)),
])
assert 'solar glare' in solar_log and 'solar veil' in solar_log
assert solar_on[SKY_ROWS - 3][W//2][2] > solar_off[SKY_ROWS - 3][W//2][2] + 30
assert solar_on[SKY_ROWS + 3][W//2][2] > solar_off[SKY_ROWS + 3][W//2][2] + 5
assert solar_on[-1] == solar_off[-1], 'solar terms escaped their projected support'
assert all(a[3] == b[3] for row, control in zip(solar_on, solar_off) for a, b in zip(row, control))
# An open sky elsewhere cannot light the wall when it covers the entire source.
assert occluded == occluded_off, 'occluded sun leaked into the sky or onto geometry'
assert solar_unmasked == solar_off

# The layer uses mipmapped RGBA8 moon artwork and skips unreadable .fct files cleanly.
moon_art = fixture_dir.parent / 'world-cache' / 'celestial' / 'moon.fct'
moon_art.parent.mkdir(parents=True, exist_ok=True)
rgba = bytes(value for y in range(32) for x in range(32) for value in
             (198, 198, 198, 255 if (2*x + 1 - 32)**2 + (2*y + 1 - 32)**2 <= 28**2 else 0))
moon_bytes = struct.pack('<4sIII', b'FCT1', 1, 32, 32) + rgba
moon_art.write_bytes(b'BAD!')
lunar_off, _ = fog_frame('lunar-clear', enabled=0)
lunar_unverified, rejected_log = fog_frame('lunar-clear', enabled=0, celestialeffects=1)
assert lunar_unverified == lunar_off and 'CELESTIAL artwork unavailable body=moon' in rejected_log
moon_art.write_bytes(moon_bytes)
lunar_on, lunar_log = fog_frame('lunar-clear', enabled=0, celestialeffects=1)
assert 'CELESTIAL artwork loaded body=moon' in lunar_log and 'LUNARGLARE recorded' in lunar_log
moon_y, moon_x = round(.17 * H), W//2
assert lunar_on[moon_y][moon_x][2] > lunar_off[moon_y][moon_x][2] + 5, 'lunar disc missing'
assert lunar_on[moon_y][moon_x + 14][2] > lunar_off[moon_y][moon_x + 14][2] + 5, 'lunar halo missing'
assert lunar_on[SKY_ROWS:] == lunar_off[SKY_ROWS:], 'lunar halo crossed opaque depth'
# Fog can change the scene colour. Compare the halo with its own fog-matched control.
lunar_fog_off, _ = fog_frame('lunar-clear', enabled=1, celestialeffects=0)
lunar_fog_on, fogged_moon_log = fog_frame('lunar-clear', enabled=1, celestialeffects=1)
assert 'LUNARGLARE recorded' in fogged_moon_log
assert lunar_fog_on[moon_y][moon_x][2] >= lunar_fog_off[moon_y][moon_x][2]
assert lunar_fog_on[moon_y][moon_x + 14][2] >= lunar_fog_off[moon_y][moon_x + 14][2]
assert all(a[3] == b[3] for row, control in zip(lunar_on, lunar_off) for a, b in zip(row, control))
assert fog_frame('lunar-occluded', enabled=0, celestialeffects=1)[0] == fog_frame('lunar-occluded', enabled=0)[0]

night_off, _ = fog_frame('night-midnight', enabled=0)
night_on, log = fog_frame('night-midnight', enabled=0, night_brightness=100)
day, day_log = fog_frame('night-day', enabled=0, night_brightness=100)
assert 'NIGHTBRIGHTNESS active' in log and 'NIGHTBRIGHTNESS active' not in day_log
assert night_on[90][130][2] > night_off[90][130][2] and day == night_off
assert night_on[10] == night_off[10], 'night fill changed the sky'
assert all(a[3] == b[3] == 96 for row, other in zip(night_on, night_off) for a, b in zip(row, other))

# Sky parity slice GPU checks (Step 3+): Horizon Haze, NightBrightness, twilight fill, etc.
write_probe_reflector()
write_probe_lamp()
check_sky_gpu(out, fixture_dir, run, W, H, SKY_ROWS)
check_fog_gpu(out, fixture_dir, run, W, H, SKY_ROWS, write_world_geometry)

vk_validation.check_logs(validation_logs)
