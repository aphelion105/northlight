#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py slow
"""Vulkan water, magma, underwater effects and reflected actors."""
from concurrent.futures import ThreadPoolExecutor
from itertools import islice
import re
import struct
import zlib

from vklayer_fixture_files import stage_layer

from vklayer_gpu_harness import (BLACK, H, SKY_ROWS, W, fixture_dir, out, run, run_parallel,
                                 write_world_geometry,
                                 validation_logs, vk_validation)
from vklayer_rain_gpu import check_effects_over_water  # noqa: E402
from vklayer_water_split_gpu import check_water_split  # noqa: E402
from vklayer_tideglass_gpu import (check_tideglass_actor_reflections, check_tideglass_budget, check_tideglass_caustic_bounce, check_tideglass_caustic_clouds, check_tideglass_caustics, check_tideglass_ground, check_tideglass_hidden_water, check_tideglass_liquids, check_tideglass_magma, check_tideglass_reflected_fog_clouds, check_tideglass_reflection_sampling, check_tideglass_reflection_scenery,
                                   check_tideglass_reflection_sources, check_tideglass_ripples, check_tideglass_ship_reflections, check_tideglass_slime,
                                    check_tideglass_immersion, check_tideglass_puddles, check_tideglass_surface_controls, check_tideglass_surface_light, check_tideglass_underwater, check_tideglass_wetness, write_liquids)  # noqa: E402
from vklayer_tideglass_shore_gpu import check_tideglass_shoreline  # noqa: E402

def water_snapshot_frame(scene, enabled, view=None):
    return run(3, directory=fixture_dir, water_scene=scene, water_view=view,
               water_snapshot=int(enabled), ao_strength=0, haze=0)


def check_water_pixel(actual, expected):
    assert all(abs(a - e) <= 1 for a, e in zip(actual, expected)), (actual, expected)


def _water_snapshot_call(scene, enabled, view=None):
    return (3, dict(directory=fixture_dir, water_scene=scene, water_view=view,
                    water_snapshot=int(enabled), ao_strength=0, haze=0))


def _tideglass_surface_call(scene, enabled, **extra):
    # A fixed animation time lets runs be compared pixel by pixel.
    root = out / f"tideglass-{scene}-{int(enabled)}{'-bare' if extra else ''}"
    root.mkdir(exist_ok=True)
    (root / 'water.ini').write_text('[Water]\nEnable=1\nSurface=1\nAnimationSeconds=2.75\nTestRain=0\n', encoding='ascii')
    return (3, dict(directory=fixture_dir, settings_root=root, water_scene=scene, haze_scene='tideglass-surface',
                    tideglass_surface=int(enabled), ao_strength=0, haze=0, depth_max=1, **extra))


def tideglass_surface_frame(scene, enabled):
    mode, kwargs = _tideglass_surface_call(scene, enabled)
    return run(mode, **kwargs)


_snapshot_scenes = ('ready', 'mixed', 'mixed-load')
_surface_scenes = ('surface', 'surface-mixed', 'surface-subpixel', 'surface-ghost')
ghost_scene = dict(directory=fixture_dir, water_scene='surface-ghost', haze_scene='tideglass-surface',
                   tideglass_surface=0, haze=0, depth_max=1)
def _distant_water_call(tag, tideglass_surface=1, **extra):
    root = out / f'distant-water-{tag}'
    root.mkdir(exist_ok=True)
    (root / 'water.ini').write_text(
        '[Water]\nEnable=1\nSurface=1\nAnimationSeconds=2.75\nTestRain=0\nWaterAtmosphere=2\nWaterGameFog=1\n', encoding='ascii')
    return (3, dict(directory=fixture_dir, settings_root=root, water_scene='surface-distant',
                    haze_scene='tideglass-surface', tideglass_surface=tideglass_surface, ao_strength=0, haze=0, depth_max=1, **extra))


_, discarded_log = run(3, water_scene='ready', water_snapshot=1, ao_strength=0, haze=0,
                       test_env={'NORTHLIGHT_TEST_RECEIVER_FIXTURE': 'store-dont-care'})
assert 'WATERSCENE captured prefix=' not in discarded_log, 'water split discarded live stencil'

for scene in ('discard', 'mixed-discard', 'discard-clear'):
    _, log = water_snapshot_frame(scene, True)
    assert ('WATERSCENE captured prefix=' in log) == (scene != 'discard-clear'), scene

_, variant_log = run(3, water_scene='mixed-discard', water_snapshot=1, ao_strength=0, haze=0,
                     test_env={'NORTHLIGHT_TEST_LIVE_VARIANT': '1'})
assert 'WATERSCENE captured prefix=mixed-secondary' in variant_log, 'terrain variant lost stencil proof'

# The client draws the whole world pass into the primary in some views.
direct_variant = dict(water_scene='discard', ao_strength=0, haze=0, reuse_world='submitted', disable_terrain_shadows=1,
                      test_env={'NORTHLIGHT_TEST_WORLD_DIRECT': '1', 'NORTHLIGHT_TEST_LIVE_VARIANT': '1'})
direct_stock, _ = run(3, water_snapshot=0, **direct_variant)
direct_split, direct_log = run(3, water_snapshot=1, **direct_variant)
assert 'WATERSCENE captured prefix=direct-draws' in direct_log, 'terrain variant in the primary lost stencil proof'
assert 'TERRAINSHADOW hidden=1' in direct_log
assert direct_split == direct_stock, 'the water copy changed the native world'

_water_batch = run_parallel([
    *[item for scene in _snapshot_scenes for item in (
        _water_snapshot_call(scene, False),
        _water_snapshot_call(scene, True),
        _water_snapshot_call(scene, True, 'color'),
        _water_snapshot_call(scene, True, 'depth'),
    )],
    _water_snapshot_call('no-resume', True, 'color'),
    _water_snapshot_call('no-resume', False),
    *[item for scene in _surface_scenes for item in (
        _tideglass_surface_call(scene, False),
        _tideglass_surface_call(scene, True),
    )],
    *[_tideglass_surface_call('surface-subpixel', enabled, test_env={'NORTHLIGHT_TEST_WATER_OVERLAY': 'none'})
      for enabled in (False, True)],
    (3, dict(ao_debug=6, **ghost_scene)),
    (3, dict(ao_debug=9, **ghost_scene)),
    _distant_water_call('clear', tideglass_surface=0),
    _distant_water_call('surf'),
    _distant_water_call('vol', worldfog=1),
    _distant_water_call('stock-clear', tideglass_surface=0),
    _distant_water_call('stock-fog', tideglass_surface=0, worldfog=1),
])
_water_results = iter(_water_batch)
for scene in _snapshot_scenes:
    (stock, _), (resumed, log), (before_color, _), (before_depth, _) = islice(_water_results, 4)
    assert stock == resumed, f'{scene}: the resumed native world changed color'
    mode = 'secondary-boundary' if scene == 'ready' else 'mixed-secondary'
    assert f'WATERSCENE captured prefix={mode}' in log and 'WATERSCENE released 1 command-buffer snapshot(s)' in log
    y = H - 15
    for x in (W // 4, W * 3 // 4):
        check_water_pixel(before_color[y][x], (191, 128, 64, 255))
        check_water_pixel(before_depth[y][x], (0, 0, 204, 255))
    check_water_pixel(before_depth[H // 8][W // 2], (0, 0, 255, 255))
    check_water_pixel(stock[y][W * 3 // 4], (128, 64, 191, 255))
    check_water_pixel(stock[H * 9 // 16][W // 4], (77, 230, 26, 255))
    check_water_pixel(stock[H * 9 // 16][W * 3 // 4], (128, 64, 191, 255))
    print(f'{scene}: retained pre-water color and depth exclude the resumed liquid draw')

(fallback, log), (no_resume_off, _) = islice(_water_results, 2)
assert 'WATERSCENE captured' not in log and fallback == no_resume_off


check_water_split(run)

_surface_results = {scene: tuple(islice(_water_results, 2)) for scene in _surface_scenes}
# The overlay of surface-subpixel is a WaterRipples draw, the game's own wading rings.
(ripples_stock, _), (ripples_surfaced, _) = _surface_results['surface-subpixel']
(bare_stock, _), (bare_surfaced, _) = islice(_water_results, 2)
assert ripples_stock[139][270] != bare_stock[139][270], 'stock water must keep the native wading rings'
assert ripples_surfaced == bare_surfaced, (
    'native wading rings show over Tideglass', ripples_surfaced[139][270], bare_surfaced[139][270])
_surface_results['surface-subpixel'] = ((bare_stock, _), _surface_results['surface-subpixel'][1])
print('Tideglass hides the native wading rings and stock water keeps them')

for scene in _surface_scenes:
    (stock, _), (surfaced, log) = _surface_results[scene]
    assert 'TIDEGLASS surface active material=water prefix=verified' in log, log[-2400:]
    wet_x, wet_y = 242, 165
    assert stock[wet_y][wet_x][:3] != surfaced[wet_y][wet_x][:3], (scene, stock[wet_y][wet_x], surfaced[wet_y][wet_x])
    assert stock[wet_y][wet_x][3] < 255, 'the wet pixel must exercise nonopaque alpha'
    assert all(a[3] == b[3] for a_row, b_row in zip(stock, surfaced) for a, b in zip(a_row, b_row))
    for label, x, y in (('sky', 252, 22), ('dry', 56, 156), ('liquid shader discard', 221, 130),
                        ('opaque foreground', 204, 148)):
        assert stock[y][x] == surfaced[y][x], (scene, label, stock[y][x], surfaced[y][x])
    # The ghost writes depth, so the water under it is no longer the visible surface.
    assert (stock[139][270] == surfaced[139][270]) == (scene == 'surface-ghost'), (scene, stock[139][270], surfaced[139][270])
    print(f'{scene}: visible water changes RGB and preserves alpha, discard and opaque foreground')

# A depth test alone can hide the water beneath the ghost. Verify the
# 45% foreground independently, including its exclusion from actor AO.
(effect, _), (actors, _) = islice(_water_results, 2)
assert abs(effect[139][270][2] - 115) <= 1, effect[139][270]
assert actors[139][270] == BLACK, actors[139][270]

# At 317 yards the fixture's native visibility has reached zero. The visible
# liquid must get the same RGB endpoint, then receive the world volume once.
(clear_water, _), (pixels, log), (volume_water, vol_log), (stock_clear, _), (stock_fogged, stock_log) = islice(_water_results, 5)
assert 'TIDEGLASS surface active' in log, log[-2400:]
wet = pixels[165][242]
assert all(abs(a-b)<=1 for a,b in zip(wet[:3], (166,102,51))), wet
assert wet[:3]!=clear_water[165][242][:3] and wet[3]==clear_water[165][242][3]
assert pixels[139][270]!=clear_water[139][270], 'stock water shows through the overlay'
for x,y in ((221,130),(204,148)):
    assert pixels[y][x]==clear_water[y][x], (x,y,pixels[y][x],clear_water[y][x])
assert volume_water[165][242][:3]!=wet[:3] and volume_water[165][242][3]==wet[3], (wet,volume_water[165][242],vol_log[-1200:])
# The transparent overlay (alpha .45) is fogged by the share it does not cover (the opaque quad pixels stay unfogged above).
assert volume_water[139][270][:3]!=pixels[139][270][:3] and volume_water[139][270][3]==pixels[139][270][3], (volume_water[139][270], pixels[139][270], vol_log[-1500:])
print('Distant water reaches native fog colour and receives the world volume, fading under partly covering overlays')

# Stock water (no Tideglass surface) writes its own depth. The world volume must fog it like any other
# surface at that depth instead of leaving it bright against the fogged scene behind.
assert 'WORLDFOG active' in stock_log, stock_log[-1200:]
assert stock_fogged[165][242][:3] != stock_clear[165][242][:3] and stock_fogged[165][242][3] == stock_clear[165][242][3], (
    'stock water stayed unfogged', stock_clear[165][242], stock_fogged[165][242])
for x, y in ((221, 130), (204, 148)):
    assert stock_fogged[y][x][3] == stock_clear[y][x][3], (x, y)
print('Stock water without a Tideglass surface receives the world volume')

# Use the same render pass for magma, ordinary water and blended effects.
magma_layer = out/'tideglass-magma'/'layer'
stage_layer(fixture_dir, magma_layer)
(magma_layer.parent/'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n', encoding='ascii')
# The magma quad stands upright, so its archive cell slopes through the whole view.
write_liquids(magma_layer.parent/'northlight-liquids-d3d11.bin', ((2, -50, 50, (-8, 90)),))
magma_options = dict(directory=magma_layer, water_scene='magma-receiver', haze_scene='tideglass-surface',
                     test_env={'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'},
                     tideglass_surface=1, ao_strength=0, haze=0, depth_max=1)
mixed_magma_options = dict(magma_options, water_scene='magma-receiver-mixed')
equal_magma_options = dict(magma_options, water_scene='magma-receiver-mixed-equal-colour')
((magma_off, _), (magma, magma_log),
 (mixed_magma, _), (bracketed_magma, bracket_log),
 (native_colour, native_colour_log), (equal_colour, _), (equal_owner, _),
 (halo, halo_log)) = run_parallel([
    (3, magma_options),
    (3, dict(magma_receiver_view=1, tideglass_magma=1, **magma_options)),
    (3, dict(magma_receiver_view=1, tideglass_magma=1, **mixed_magma_options)),
    (3, dict(magma_receiver_view=1, tideglass_magma=1, tideglass_magma_bracket=1, **mixed_magma_options)),
    (3, dict(magma_receiver_view=5, tideglass_magma=1, tideglass_magma_bracket=1, **mixed_magma_options)),
    (3, dict(magma_receiver_view=5, tideglass_magma=1, tideglass_magma_bracket=1, **equal_magma_options)),
    (3, dict(magma_receiver_view=1, tideglass_magma=1, tideglass_magma_bracket=1, **equal_magma_options)),
    (3, dict(magma_receiver_view=2, tideglass_magma=1, **magma_options)),
])
assert 'TIDEGLASS magma receiver active material=magma draws=1 prefix=verified' in magma_log, magma_log[-2400:]
assert magma[161][90] == (255,0,115,magma_off[161][90][3])
assert len([(x,y) for y in range(H) for x in range(W) if magma[y][x] != magma_off[y][x]]) > 3000
assert all(magma[y][W//2:] == magma_off[y][W//2:] for y in range(H))
for x,y in ((55,20),(116,130),(40,135),(250,165)):
    assert magma[y][x] == magma_off[y][x], (x,y,magma[y][x],magma_off[y][x])
assert all(a[3] == b[3] for row, control in zip(magma, magma_off) for a,b in zip(row, control))
print('Tideglass magma receiver: typed depth passed; water, sky, native discard and transparent pixels stayed unchanged')

assert 'TIDEGLASS magma native depth bracket captured draws=1' in bracket_log, bracket_log[-2400:]
assert 'TIDEGLASS magma receiver validates causal depth and projected coverage' in bracket_log
assert bracketed_magma == mixed_magma == magma, 'native depth bracket changed the visible typed receiver or admitted a foreground occluder'
print('Tideglass magma bracket: exact projected raster and native depth-before/after recover only the visible receiver')

assert 'TIDEGLASS magma witness active source=native-block-colour classification=full-frame' in native_colour_log
assert native_colour[161][90][:2] == (255,255) and native_colour[161][90][2] > 16, native_colour[161][90]
assert equal_colour[161][90][:2] == (255,0) and equal_colour[161][90][2] > 16, equal_colour[161][90]
assert equal_owner[161][90][:3] != (255,0,115), equal_owner[161][90]
print('Tideglass magma witness: visible native color writes can be identified without admitting equal-depth pixels')

assert 'TIDEGLASS magma halo prepared 80x45 source=typed-receiver' in halo_log, halo_log[-2400:]
assert halo[161][90][2] == 255 and 91 <= halo[161][90][1] <= 95, halo[161][90]
assert all(halo[y][W//2:] == magma_off[y][W//2:] for y in range(H))
for x,y in ((55,20),(116,130),(40,135),(250,165)):
    assert halo[y][x] == magma_off[y][x]
assert all(a[3] == b[3] for row, control in zip(halo, magma_off) for a,b in zip(row, control))
print('Tideglass magma halo: Native kernel reconstructed occupied depth at quarter resolution')

((glowing_magma, glow_log),
 (shaded_magma, shade_log),
 (bracketed_shade, _),
 (combined_magma, _),
 (unshaded_witness, _),
 (shade_witness, witness_log),
 (projected_magma, projected_log),
 (retried_magma, retry_log),
 (queued_magma, queue_log)) = run_parallel([
    (3, dict(tideglass_magma_glow=1, **magma_options)),
    (3, dict(tideglass_magma_shade=1, magma_shade_sequence=1, **magma_options)),
    (3, dict(tideglass_magma_shade=1, tideglass_magma_bracket=1, **mixed_magma_options)),
    (3, dict(tideglass_magma_shade=1, tideglass_magma_glow=1, **magma_options)),
    (3, dict(magma_receiver_view=3, tideglass_magma=1, **magma_options)),
    (3, dict(magma_receiver_view=3, tideglass_magma_shade=1, **magma_options)),
    (3, dict(magma_receiver_view=4, tideglass_magma_shade=1, **magma_options)),
    (3, dict(tideglass_magma_shade=1, magma_shade_sequence=2, **magma_options)),
    (3, dict(tideglass_magma_shade=1, magma_shade_sequence=3, **magma_options)),
])
assert 'TIDEGLASS magma glow active source=Native shore=screen haloLevels=7' in glow_log, glow_log[-2400:]
glow_pixels = [(x,y) for y in range(H) for x in range(W) if glowing_magma[y][x] != magma_off[y][x]]
assert glow_pixels, 'the Native glow did not affect any adjacent receiver pixels'
assert all(magma[y][x] == magma_off[y][x] for x,y in glow_pixels), 'scene glow painted magma itself'
assert all(glowing_magma[y][x][3] == magma_off[y][x][3] for x,y in glow_pixels)
for x,y in ((55,20),(250,165),(270,139)):
    assert glowing_magma[y][x] == magma_off[y][x], (x,y,glowing_magma[y][x],magma_off[y][x])
# The see-through quad fades the glow behind it, D3D9 does not cut it out.
covered, plain = glowing_magma[135][40], magma_off[135][40]
assert all(a >= b for a,b in zip(covered, plain)) and covered[2] > plain[2], (covered, plain)
print(f'Tideglass stock screen magma glow: {len(glow_pixels)} adjacent opaque pixels lit')

assert shade_log.count('TIDEGLASS magma pattern textures allocated') == 1, shade_log[-2400:]
assert shade_log.count('TIDEGLASS magma patterns baked cells=1024 slope=1024 noise=512 foam=1024 flow=512') == 1, shade_log[-2400:]
assert 'TIDEGLASS magma patterns resident: reuse device textures' in shade_log, shade_log[-2400:]
assert 'TIDEGLASS magma shade active source=Native patterns=authored' in shade_log, shade_log[-2400:]
changed_shade = [(x,y) for y in range(H) for x in range(W) if shaded_magma[y][x] != magma_off[y][x]]
assert len(changed_shade) > 3000
assert all(magma[y][x] == (255,0,115,magma_off[y][x][3]) for x,y in changed_shade)
assert all(shaded_magma[y][x][3] == magma_off[y][x][3] for x,y in changed_shade)
print(f'Tideglass Native magma shade: {len(changed_shade)} admitted pixels shaded and the authored bake reused')
assert len({shaded_magma[y][x][:3] for x,y in changed_shade}) > 8

assert bracketed_shade == shaded_magma, 'native depth bracket wrote outside the exact-depth fixture receiver'

assert all(combined_magma[y][x] == (shaded_magma[y][x] if shaded_magma[y][x] != magma_off[y][x] else glowing_magma[y][x])
           for y in range(H) for x in range(W)), 'magma shade and adjacent glow disagree when combined'

assert 'TIDEGLASS magma witness active source=before-after-world classification=full-frame' in witness_log, witness_log[-2400:]
for x,y in changed_shade:
    before, after = magma_off[y][x], shaded_magma[y][x]
    delta = max(abs(a-b) for a,b in zip(before[:3], after[:3]))
    assert unshaded_witness[y][x] == (255,255,0,before[3]), (x,y,unshaded_witness[y][x])
    assert shade_witness[y][x] == (255,255,delta,before[3]), (x,y,shade_witness[y][x],delta)
assert all(a[:3] == (0,0,0) for row in shade_witness for a in row[W//2:])
print('Tideglass magma witness: the encoded same-frame RGB delta matches every changed receiver pixel')

assert 'TIDEGLASS magma witness active source=projected-coverage classification=full-frame' in projected_log
assert 'TIDEGLASS magma shade active' not in projected_log
assert projected_magma[161][90][:3] == (255,255,255) and projected_magma[20][55][:3] == (0,0,0)
assert sum(px[:3] == (255,255,255) for row in projected_magma for px in row) > len(changed_shade)
print('Tideglass magma witness: projected coverage is distinct from the final depth-qualified receiver')

assert retry_log.count('TIDEGLASS magma pattern textures allocated') == 1
assert retry_log.count('TIDEGLASS magma patterns baked cells=1024 slope=1024 noise=512 foam=1024 flow=512') == 2
assert 'TIDEGLASS magma patterns resident: reuse device textures' in retry_log
assert retried_magma == shaded_magma, 'abandoning a magma bake affected the next submitted frame'
print('Tideglass magma bake: an abandoned recording rebuilt and then reused the exact patterns')
assert queued_magma == shaded_magma
if re.search(r'queue family=\d+ count=2', queue_log):
    assert queue_log.count('TIDEGLASS magma pattern textures allocated') == 1
    assert queue_log.count('TIDEGLASS magma patterns baked cells=1024') == 1
    assert 'TIDEGLASS magma patterns published producer queue=' in queue_log
    assert 'TIDEGLASS magma patterns synchronized consumer queue=' in queue_log
    print('Tideglass magma bake: a second graphics queue reused identical output with timeline synchronization')

reflection_options = dict(directory=fixture_dir, water_scene='reflection', haze_scene='tideglass-surface',
                          tideglass_surface=1, ao_strength=0, haze=0, depth_max=1)
(wake_off, wake_off_log), (wake_on, wake_on_log) = run_parallel([
    (3, dict(tideglass_wakes=enabled, **reflection_options)) for enabled in (0, 1)
])
assert 'TIDEGLASS ship wakes active' not in wake_off_log
assert 'TIDEGLASS ship wakes active' in wake_on_log
changed_wake = sum(px[:3] != ref[:3] for row, control in zip(wake_on, wake_off) for px, ref in zip(row, control))
assert 20 < changed_wake < W*H//2, f'Tideglass wakes affected {changed_wake} pixels'
assert wake_on[:SKY_ROWS] == wake_off[:SKY_ROWS]
assert all(px[3] == ref[3] for row, control in zip(wake_on, wake_off) for px, ref in zip(row, control))
print(f'Tideglass ship wakes changed {changed_wake} water pixels with sky and alpha preserved')

stock, _ = tideglass_surface_frame('surface-no-resume', False)
fallback, log = tideglass_surface_frame('surface-no-resume', True)
assert fallback == stock and 'TIDEGLASS surface active' not in log


rain_layer = out / 'tideglass-rain' / 'layer'
stage_layer(fixture_dir, rain_layer)


def water_rings_frame(pose, test_rain):
    (rain_layer.parent / 'water.ini').write_text(
        '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nWaveStrength = .35\n'
        # The storm must not dull the water or hide the sun's light on it here, so that only the rings can change it.
        f'RainRingStrength = 10\nOvercastWater = 0\nSpecular = 0\nScatter = 0\nTestRain = {test_rain}\n', encoding='ascii')
    return run(3, directory=rain_layer, water_scene='reflection', haze_scene=pose, tideglass_surface=1,
               ao_strength=0, haze=0, rainfog=0, rain_lens=0, depth_max=1, day_fraction=.5)


dry_water, dry_log = water_rings_frame('tideglass-surface', -1)
wet_water, wet_log = water_rings_frame('rain-haze', -1)
forced_dry, forced_dry_log = water_rings_frame('rain-haze', 0)
marker = 'TIDEGLASS rain rings active'
assert 'TIDEGLASS surface active material=water prefix=verified' in dry_log and marker not in dry_log
assert f'{marker} model=analytic intensity=1.000' in wet_log, wet_log[-1800:]
assert forced_dry == dry_water and marker not in forced_dry_log
assert all(a[3] == b[3] for a_row, b_row in zip(dry_water, wet_water) for a, b in zip(a_row, b_row))
changes = [(x, y) for y in range(H) for x in range(W) if dry_water[y][x][:3] != wet_water[y][x][:3]]
assert len(changes) > 25 and all(9 <= x <= 310 and 106 <= y <= 178 for x, y in changes)
print(f'Analytic Tideglass rain rings changed {len(changes)} visible water pixels with fog and the rain lens off')


(reflection_off, reflection_off_log), (reflection_on, reflection_on_log), (reflection_debug, _) = run_parallel([
    (3, dict(tideglass_reflections=enabled, tideglass_reflection_view=debug, **reflection_options))
    for enabled, debug in ((0, 0), (1, 0), (1, 1))
])
assert 'TIDEGLASS reflections active mode=screen-space' not in reflection_off_log
assert 'TIDEGLASS reflections active mode=screen-space' in reflection_on_log, reflection_on_log[-1500:]
green_hits = [(x, y) for y in range(H * 3 // 5, H) for x in range(W)
              if reflection_debug[y][x][0] <= 2 and reflection_debug[y][x][2] <= 2
              and 174 <= reflection_debug[y][x][1] <= 181]
changed_hits = sum(reflection_off[y][x] != reflection_on[y][x] for x, y in green_hits)
assert len(green_hits) > 40 and changed_hits > 40, (len(green_hits), changed_hits)
assert all(a[3] == b[3] for row_a, row_b in zip(reflection_off, reflection_on) for a, b in zip(row_a, row_b))
print(f'Tideglass screen reflection: {len(green_hits)} visible scenery hit pixels, {changed_hits} changed final pixels')

# Use the asynchronously loaded archive for the same current-map selection as
# the stock layer. Two pools share the verified ordinary-water snapshot.
plane_layer = out / 'tideglass-receiver' / 'layer'
stage_layer(fixture_dir, plane_layer)
(plane_layer.parent / 'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n', encoding='ascii')


def receiver_archive(height, root=plane_layer.parent):
    # The fixture camera faces world X from the map origin. A WMO water cell
    # eight yards ahead spans the boundary between the two map tiles.
    raw = struct.pack('<BB13f', 255, 1, -12, 4, -4, height, 14, -4, height,
                      4, 4, height, 14, 4, height)
    packed = zlib.compress(raw)
    header = struct.pack('<8sQI', b'NLLIQ12', 20+len(packed), 2)
    directory = b''.join(struct.pack('<BBBQII', 8, x, 31, 20, len(packed), len(raw))+b'kalimdor' for x in (31, 32))
    (root / 'northlight-liquids-d3d11.bin').write_bytes(header+packed+directory)


plane_options = dict(directory=plane_layer, water_scene='reflection-pools', haze_scene='tideglass-surface',
                     tideglass_surface=1, tideglass_reflections=1, ao_strength=0, haze=0, depth_max=1)
# As many frames as the views below, so both have the same remembered sky.
unchanged_pools, _ = run(3, actor_occlusion=False, **plane_options)
coverage = []
for height in (-1, -3, -2):
    receiver_archive(height)
    picture, log = run(3, receiver_plane=True, **plane_options)
    assert f'TIDEGLASS receiver plane fixture height={height:.3f}' in log, log[-2400:]
    changed = [(x,y) for y in range(H) for x in range(W) if picture[y][x] != unchanged_pools[y][x]]
    if height == -2:
        assert not changed, f'a plane with no matching receiver changed {len(changed)} pixels'
        continue
    assert len(changed) > 400, f'only {len(changed)} pixels matched the plane at {height} yards'
    assert all(9 <= x <= 310 and H*.59 <= y+.5 < H*.99 and (x < W//2 if height == -1 else x > W//2) for x,y in changed)
    assert all(picture[y][x] == (255,0,255,unchanged_pools[y][x][3]) for x,y in changed)
    coverage.append(len(changed))
print(f'Tideglass receiver planes selected {coverage} pixels in separate pools; the unmatched plane preserved every pixel')


def isolated_frame(mode, **kwargs):
    # Liquid and surface-control checks update their own water.ini and archives
    # between frames. Keep their order and roots, isolate images and logs.
    return run(mode, _isolated=True, settings_root=kwargs['directory'].parent, **kwargs)


# Independent checks own separate client directories. The existing bounded
# scene pool still schedules their batches and returns each in input order.
with ThreadPoolExecutor(max_workers=5) as checks:
    pending = [
        checks.submit(check_effects_over_water, run_parallel, fixture_dir, out / 'effects-over-water'),
        checks.submit(check_tideglass_liquids, isolated_frame, fixture_dir, out / 'tideglass-liquids'),
        checks.submit(check_tideglass_magma, run_parallel, fixture_dir, out / 'tideglass-magma-controls'),
        checks.submit(check_tideglass_surface_controls, isolated_frame, fixture_dir, out / 'tideglass-surface-controls'),
        checks.submit(check_tideglass_surface_light, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-surface-light'),
        checks.submit(check_tideglass_caustics, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-caustics'),
        checks.submit(check_tideglass_caustic_clouds, run_parallel, write_world_geometry, fixture_dir, out / 'clouds'),
        checks.submit(check_tideglass_caustic_bounce, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-caustic-bounce'),
        checks.submit(check_tideglass_ripples, run, run_parallel, fixture_dir, out / 'tideglass-ripples'),
        checks.submit(check_tideglass_ground, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-ground'),
        checks.submit(check_tideglass_wetness, run_parallel, fixture_dir, out / 'tideglass-wetness'),
        checks.submit(check_tideglass_puddles, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-puddles'),
        checks.submit(check_tideglass_slime, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-slime'),
        checks.submit(check_tideglass_reflection_scenery, run_parallel, write_world_geometry, fixture_dir, out / 'scenery'),
        checks.submit(check_tideglass_reflection_sources, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-reflection-sources'),
        checks.submit(check_tideglass_reflected_fog_clouds, run_parallel, fixture_dir, out / 'tideglass-reflected-fog-clouds'),
        checks.submit(check_tideglass_reflection_sampling, run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-reflection-sampling'),
        checks.submit(check_tideglass_actor_reflections, run_parallel, write_world_geometry, receiver_archive, fixture_dir, out / 'actors'),
        checks.submit(check_tideglass_ship_reflections, run_parallel, write_world_geometry, receiver_archive, fixture_dir, out / 'ships'),
    ]
    for check in pending:
        check.result()

check_tideglass_shoreline(run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-shoreline')
check_tideglass_budget(run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-budget')
check_tideglass_hidden_water(run_parallel, fixture_dir, out / 'tideglass-hidden')

(dry, dry_log), (off, _), *underwater = run_parallel([
    (3, dict(directory=fixture_dir, haze_scene='underwater', quads=True, underwater_medium=medium,
             tideglass_underwater=enabled, tideglass_slime=int(medium == 'slime'), ao_strength=0, haze=0))
    for medium, enabled in (('dry', 1), ('water', 0), ('water', 1), ('slime', 1))
])
assert dry == off and 'TIDEGLASS underwater active' not in dry_log
for medium, (submerged, log) in zip(('water', 'slime'), underwater):
    assert f'TIDEGLASS underwater active medium={medium}' in log, log[-1600:]
    y = H - 12
    for x in (W // 4, W * 3 // 4):   # the left one lies under a see-through effect
        blue, green, red, _ = submerged[y][x]
        assert (blue > red if medium == 'water' else green > blue), (medium, x, blue, green, red)
        assert submerged[y][x] != dry[y][x], (medium, x)
    assert all(a[3] == b[3] for row_a, row_b in zip(submerged, dry) for a, b in zip(row_a, row_b)), medium
    print(f'Tideglass under {medium}: absorption, masks and alpha verified')
check_tideglass_immersion(run_parallel, fixture_dir)
check_tideglass_underwater(run_parallel, write_world_geometry, fixture_dir, out / 'tideglass-underwater')

# Mirror the same recorded model through a known horizontal plane. The
# inspector obtains occupancy from the reflected depth, not the RGB output.
mirror_options = dict(directory=fixture_dir, ao_strength=0, haze=0)
(left, mirror_log), (right, moved_log), (rigid, rigid_log), (rigid_ref, _) = run_parallel([
    (3, dict(actor_mirror=True, haze_scene='static-sun-actor-mirror', **mirror_options)),
    (3, dict(actor_mirror=True, haze_scene='static-sun-actor-mirror-moved', **mirror_options)),
    (3, dict(actor_mirror=True, haze_scene='static-sun-actor-mirror-rigid', **mirror_options)),
    (3, dict(haze_scene='static-sun-actor-mirror-rigid', **mirror_options)),
])


def reflected_pixels(image):
    return {(x, y) for y, row in enumerate(image) for x, pixel in enumerate(row) if pixel[3] == 255 and any(pixel[:3])}

left_pixels, right_pixels = reflected_pixels(left), reflected_pixels(right)
assert 400 < len(left_pixels) < 1600 and len(left_pixels) == len(right_pixels)
assert max(x for x, _ in left_pixels) < W//2 < min(x for x, _ in right_pixels)
assert all(y > H*2//3 for _, y in left_pixels | right_pixels)
assert all('TIDEGLASS actor mirror fixture direct=1' in log for log in (mirror_log, moved_log))
assert 'TIDEGLASS actor mirror fixture' not in rigid_log and rigid == rigid_ref
print(f'Tideglass reflected actor snapshot: {len(left_pixels)} colour and depth hits moved across the waterline view')

# The reflected direct M2 is around 24 yards away. An off-screen archive wall
# at 10 yards protects it, while a wall at 38 yards leaves the actor in front.
(plane_layer.parent / 'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n'
    'ReflectionProducer = 3\nReflectionSurfaceFlat = 1\nReflectionResolution = 100\n', encoding='ascii')
receiver_archive(-1)


def reflected_occlusion_batch(wall, specs):
    cache = plane_layer.parent/'world-cache'
    if wall is None:
        (cache/'Kalimdor'/'32_32.fg3').unlink(missing_ok=True)
    else:
        write_world_geometry([(wall, -30, -.8), (wall, 30, -.8), (wall, 30, 30), (wall, -30, 30)],
                             [(0, 1, 2, 0), (0, 2, 3, 0)],
                             cache_root=cache)
    return run_parallel([
        (3, dict(plane_options, haze_scene='static-sun-actor-mirror', water_scene=scene,
                 actor_occlusion=actors, static_mirror=1, tideglass_actor_mirror=int(actors),
                 tideglass_reflection_view=6))
        for actors, scene in specs
    ])


((far_wall, far_wall_log), (far_ref, _),
 (screen_wall, screen_wall_log), (screen_ref, _),
 (subpixel, subpixel_log), (subpixel_ref, _)) = reflected_occlusion_batch(38, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
    (True, 'reflection-pools-screen'), (False, 'reflection-pools-screen'),
    (True, 'reflection-pools-subpixel'), (False, 'reflection-pools-subpixel'),
])
((near_wall, near_wall_log), (near_ref, _)) = reflected_occlusion_batch(10, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
])
((no_archive, no_archive_log), (no_archive_ref, _)) = reflected_occlusion_batch(None, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
])
assert all('TIDEGLASS actor reflection submitted flat-plane static-cache' in log
           for log in (far_wall_log, near_wall_log, screen_wall_log, subpixel_log)), far_wall_log[-2400:]
assert near_wall == near_ref and screen_wall == screen_ref and no_archive == no_archive_ref
assert 'TIDEGLASS actor reflection submitted' not in no_archive_log and 'TIDEGLASS static mirror active' not in no_archive_log
actor_pixels = [(x,y) for y in range(H) for x in range(W) if far_wall[y][x] != far_ref[y][x]]
assert len(actor_pixels) > 40 and all(10 <= x < W//2 and y > H//2 for x,y in actor_pixels)
assert all(far_wall[y][x] == (255,0,255,far_ref[y][x][3]) for x,y in actor_pixels)
assert sum(a != b and a[:3] == (255,0,255) for row, control in zip(subpixel, subpixel_ref) for a,b in zip(row, control)) > 40
print(f'Tideglass actor reflection: {len(actor_pixels)} pixels in front of scenery; nearer static and screen hits won')

vk_validation.check_logs(validation_logs)
