#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py
"""Vulkan extended dynamic depth state compared with fixed depth state."""
from pathlib import Path
import os
import re
import struct

from vklayer_receiver_gpu import OVERRIDE, ROOM_COMPOSITE
from vklayer_gpu_harness import (H, W, WHITE, check_menu_weather_restore, exe, fixture_dir,
                                 out, run, shaders, write_world_geometry,
                                 validation_logs, vk_validation)
from vklayer_fog_gpu import compile_spell_fog_consumer
from vklayer_terrain_weather_gpu import check_terrain_weather  # noqa: E402
from vklayer_weather_texture_gpu import check_weather_textures  # noqa: E402
from vklayer_wmo_gpu import check_wmo_cavity  # noqa: E402
from vklayer_water_split_gpu import check_water_split  # noqa: E402

static = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH': '0'}
dynamic = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH': '1'}
scene = dict(quads=True, live_projection=0)
visible_quad = {'NORTHLIGHT_TEST_FOG_EFFECT': 'web'}
static_color, _ = run(0, test_env=static | visible_quad, **scene)
dynamic_color, _ = run(0, test_env=dynamic | visible_quad, **scene)
assert static_color[150][40] != static_color[150][280], 'ordinary scene did not draw the visible quad'
assert dynamic_color == static_color, 'dynamic depth changed ordinary rendering'
print('Dynamic depth matches the static reference with effects disabled')
_, log = run(0, test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_COPIES': '1'}, **scene)
assert log.count('DYNDEPTH clone P=') == 2, log[-2500:]
assert len(re.findall(r'DYNDEPTH fixture pipeline=\w+ reused=1', log)) == 2, log[-2500:]
assert 'DYNDEPTH stats pipelines=0 clones=2 failed=0 worstMs=' in log, log[-2500:]
static_mask, _ = run(3, ao_debug=6, test_env=static, **scene)
dynamic_mask, log = run(3, ao_debug=6, test_env=dynamic, **scene)
assert (static_mask[150][40], static_mask[150][280]) == ((0, 0, 255, 255), (255, 0, 0, 255))
assert dynamic_mask == static_mask, 'dynamic depth lost effect or liquid masks'
assert 'DYNDEPTH clone' in log and 'dynamic state not replayed' not in log
static_actor, _ = run(3, actor_scene='indirect', ao_debug=9, test_env=static)
dynamic_actor, actor_log = run(3, actor_scene='indirect', ao_debug=9, test_env=dynamic)
assert static_actor[96][230] == WHITE and static_actor[105][230] == (0, 0, 0, 255)
assert dynamic_actor == static_actor, 'dynamic actor lost filtered coverage after shader module destruction'
assert 'AOACTOR indirect replay batches=1' in actor_log and 'actor mask view' in actor_log
actor_copy = re.search(r'DYNDEPTH fixture actor mask P=(\w+) filtered=1', actor_log)
assert actor_copy and f'clone={actor_copy[1]}' in actor_log, actor_log[-3500:]
for mask_setting in (0, 1):
    static_ao, _ = run(3, masks=mask_setting, test_env=static, **scene)
    dynamic_ao, _ = run(3, masks=mask_setting, test_env=dynamic, **scene)
    assert dynamic_ao == static_ao, f'dynamic depth changed contact AO with masks={mask_setting}'
water = dict(water_scene='mixed', water_snapshot=1, ao_strength=0, haze=0)
static_water, _ = run(3, test_env=static, **water)
dynamic_water, water_log = run(3, test_env=dynamic, **water)
assert 'WATERSCENE captured prefix=mixed-secondary' in water_log, water_log[-2400:]
assert dynamic_water == static_water, 'split replay changed world or liquid geometry'
no_copy, fallback_log = run(3, test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_NO_COPY': '1'}, **water)
assert 'WATERSCENE fallback: unavailable draw pipeline' in fallback_log, fallback_log[-2400:]
assert 'WATERSCENE captured' not in fallback_log and no_copy == static_water
check_water_split(run)
check_water_split(run, dynamic_depth=True)
_, variants_log = run(3, ao_debug=6, sun_step='same',
                      test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_KEYS': '1'}, **scene)
copies = re.findall(r'DYNDEPTH clone P=(\w+) key=([^ ]+)', variants_log)
assert len(copies) == 3 and len(set(copies)) == 3, copies
assert len({pipeline for pipeline, _ in copies}) == 2, copies
threaded, threaded_log = run(3, ao_debug=6,
                             test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_CONCURRENT': '1'}, **scene)
assert threaded == static_mask, 'parallel command recording changed the submitted masks'
assert len(re.findall(r'DYNDEPTH clone P=\w+ key=1/0/op0/', threaded_log)) == 1, threaded_log[-3000:]
drained, drained_log = run(3, ao_debug=6,
                           test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_DRAIN': '1'}, **scene)
assert drained == static_mask
assert drained_log.count('DYNDEPTH fixture deferred copies for device drain P=') == 2, drained_log[-3000:]
assert 'DYNDEPTH stats pipelines=0 clones=2 failed=0' in drained_log, drained_log[-3000:]
sky = dict(haze_scene='solar-clear', day_fraction='0.5', ao_strength=0, haze=0, celestialeffects=1, celestialstyle=0, extra_frames=1)
visibility = {}
for band in ('dome', 'dome,cloud'):
    static_sky, static_log = run(3, sky_band=band, test_env=static, **sky)
    dynamic_sky, dynamic_log = run(3, sky_band=band, test_env=dynamic, **sky)
    assert dynamic_sky == static_sky, f'dynamic depth changed the sky layers with {band}'
    samples = [re.search(r'SKYLAYERS vis body=0 sample=([0-9.]+)', text) for text in (static_log, dynamic_log)]
    assert all(samples) and samples[0][1] == samples[1][1], (band, dynamic_log[-2500:])
    visibility[band] = float(samples[1][1])
assert visibility['dome,cloud'] < visibility['dome'] - .1, visibility
compile_spell_fog_consumer(shaders)
fog = dict(haze_scene='level', ao_strength=0, haze=0, worldfog=1, fogterrain=0, fognoise=0)
for mode, extra in (('consumer-layer-reuse', None), ('consumer-layer-inline', 1)):
    unfogged_draw, _ = run(3, spell_fog='consumer-layer' if extra is None else mode, extra_frames=extra, test_env=dynamic, **fog)
    static_fog, _ = run(3, spell_fog=mode, spell_fog_layer=True, extra_frames=extra, test_env=static, **fog)
    dynamic_fog, fog_log = run(3, spell_fog=mode, spell_fog_layer=True, extra_frames=extra, test_env=dynamic, **fog)
    assert 'SPELLFOG stock additive draw leased' in fog_log, (mode, fog_log[-2500:])
    assert dynamic_fog[H*3//4][W//4][2] < unfogged_draw[H*3//4][W//4][2], f'{mode}: the dynamic draw got no spell fog'
    assert all(abs(a - b) <= 1 for row, control in zip(dynamic_fog, static_fog) for p, q in zip(row, control) for a, b in zip(p, q)), mode
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)])
shadow = dict(haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0, ao_strength=0, haze=0)
unshadowed, _ = run(3, actor_shadows=0, test_env=static, **shadow)
static_shadow, _ = run(3, actor_shadows=1, test_env=static, **shadow)
dynamic_shadow, shadow_log = run(3, actor_shadows=1, test_env=dynamic, **shadow)
assert static_shadow != unshadowed and 'STATICSUN actors active' in shadow_log, shadow_log[-3500:]
assert dynamic_shadow == static_shadow, 'dynamic depth changed the actor shadow'
manifest = shaders / 'manifest.txt'
original = manifest.read_bytes()
catalogue = out / 'world-cache/lights/Kalimdor.fgl'
catalogue.write_bytes(b'FGL1' + struct.pack('<3I8fQII', 2, 48, 1, 24, 0, -4, .8, .2, .08, 1, 9, 1, 3, 0))
receiver = dict(haze_scene='catalogue-lamps', ao_strength=0, haze=0, static_shadows=0,
                catalogue_lamps=1, receiver_marks=OVERRIDE)
inline = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_INLINE': '1'}
manifest.write_bytes(original.replace(b'name Diffuse_T1:0', b'name MapObjFixture:0'))
try:
    static_inline, static_log = run(3, test_env=static | inline, **receiver)
    dynamic_inline, inline_log = run(3, test_env=dynamic | inline, **receiver)
    unmarked, unmarked_log = run(3, test_env=dynamic | inline, receiver_fixture='dynamic-masks', **receiver)
    no_copy_env = dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_NO_COPY': '1'}
    _, writer_log = run(3, test_env=no_copy_env, receiver_fixture='writer', **receiver)
    _, stencil_off_log = run(3, test_env=dynamic, receiver_fixture='stencil-toggle-off', **receiver)
    _, stencil_on_log = run(3, test_env=no_copy_env, receiver_fixture='stencil-toggle-on', **receiver)
    mixed_receiver = dict(receiver, water_scene='mixed', water_snapshot=1)
    mixed_receiver_logs = [run(3, test_env=depth | {'NORTHLIGHT_TEST_MIXED_RECEIVER': '1'}, **mixed_receiver)[1]
                           for depth in (static, dynamic)]
finally:
    manifest.write_bytes(original)
assert ROOM_COMPOSITE in static_log, static_log[-3500:]
assert ROOM_COMPOSITE in inline_log, inline_log[-3500:]
assert static_inline[140][270] != static_inline[140][300], 'the draw after the inline effect did not render'
assert dynamic_inline == static_inline, 'the draw after the receiver mark lost game depth state'
assert 'DYNDEPTH clone' in unmarked_log, unmarked_log[-3500:]
assert 'RECEIVERMARK composite' not in unmarked_log, 'receiver mark used unset dynamic stencil masks'
assert unmarked[140][270] == static_inline[140][270], 'stencil mask fallback changed the following game draw'
assert 'DYNDEPTH clone P=' not in writer_log, 'the writer case created an effect copy'
assert 'RECEIVERMARK fallback=client-pipeline-writes-0x70' in writer_log, 'the game stencil writer went undetected'
for mixed_log in mixed_receiver_logs:
    assert ROOM_COMPOSITE in mixed_log, mixed_log[-3500:]
    assert 'WATERSCENE captured prefix=mixed-secondary' in mixed_log, mixed_log[-3500:]
    assert 'WATERSCENE fallback' not in mixed_log, 'a marked receiver cost the water snapshot'
assert ROOM_COMPOSITE in stencil_off_log, 'an unused stencil toggle switched the marks off'
assert 'RECEIVERMARK fallback' not in stencil_off_log, stencil_off_log[-3500:]
assert 'DYNDEPTH clone P=' not in stencil_on_log, 'the stencil toggle case created an effect copy'
assert 'RECEIVERMARK fallback=client-pipeline-writes-0x70' in stencil_on_log, 'a draw that enabled stencil writes went undetected'
restore_scene = dict(scene, reuse_world='submitted', world_inline=True, ao_debug=6)
restore_knob = 'NORTHLIGHT_TEST_DYNAMIC_DEPTH_DEPTHLESS'
unbound_control, _ = run(3, test_env=dynamic | {restore_knob: 'unbound-reissue'}, **restore_scene)
unbound, unbound_log = run(3, test_env=dynamic | {restore_knob: 'unbound'}, **restore_scene)
assert 'CONTACTAO first injection' in unbound_log, unbound_log[-3500:]
assert unbound == unbound_control, 'world effects lost depth state set before the first pipeline bind'
check_menu_weather_restore(dynamic)
check_wmo_cavity(out / 'wmo-dynamic', exe, fixture_dir, shadowed=True, dynamic_depth=True, validation_logs=validation_logs)
check_weather_textures(out / 'weather-dynamic', exe, fixture_dir, dynamic_depth=True, validation_logs=validation_logs)
restored_control, _ = run(3, test_env=dynamic | {restore_knob: 'reissue'}, **restore_scene)
before_restore = len(validation_logs)
restored, restore_log = run(3, test_env=dynamic | {restore_knob: 'reuse'}, **restore_scene)
assert 'CONTACTAO first injection' in restore_log and 'DYNDEPTH clone P=' in restore_log, restore_log[-3500:]
if os.environ.get(vk_validation.KNOB):
    new_logs = validation_logs[before_restore:]
    assert len(new_logs) == 1, new_logs
    validation = new_logs[0].read_text(encoding='utf-8')
    assert vk_validation.summary(validation)['loaded'], 'Vulkan validation did not load'
    assert not re.search(r'VUID-vkCmdDraw-None-0784[345]', validation), 'world effects invalidated the next draw\'s depth state'
assert restored == restored_control, 'the draw after a depthless bind lost its depth comparison'
if stock_terrain := os.environ.get('NORTHLIGHT_TEST_STOCK_TERRAIN_SHADERS'):
    check_terrain_weather(out / 'dynamic-terrain', exe, fixture_dir, Path(stock_terrain), dynamic_depth=True, validation_logs=validation_logs)

vk_validation.check_logs(validation_logs)
