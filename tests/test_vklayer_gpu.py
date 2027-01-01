#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py
"""Vulkan loader, effect host, ambient occlusion, masks, bloom and installed stub."""
import os
import re
import shutil
import subprocess
import sys

from vklayer_fixture_files import stage_layer

from vklayer_gpu_harness import (BLACK, BOX, H, MAGENTA, SKY_ROWS, W, WHITE, check_menu_weather_restore,
                                 exe, fixture_dir, fp, layer, layer_dir, out, run, run_parallel, shaders,
                                 validation_logs, vk_validation)
from vklayer_hdr_fixture import check_hdr_fixture, check_stock_hdr, compile_hdr_fixture  # noqa: E402

# Off: the layer loads and passes everything through.
pixels, log = run(0)
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'vklayer-gpu.exe' in log, log[:400]
assert 'first injection' not in log, 'mode 0 injected a pass'
assert all(p == WHITE for row in pixels for p in row), 'mode 0 changed the frame'

# The same scene with only a readback must never trigger effects.
_, skipped = run(3, test_env={'NORTHLIGHT_TEST_READBACK_ONLY': '1'})
assert 'first injection' not in skipped and 'WORLD_SKIP reason=unverified-transfer' in skipped, skipped[-1200:]
pixels, mixed = run(3, quads=True, ao_strength=0, haze=0, test_env={'NORTHLIGHT_TEST_MIXED_UI': '1'})
assert mixed.count('WORLD_INJECT boundary=ui') == 1, mixed[-1200:]
# A half-transparent green draw over white, then a second draw using the restored bindings.
for x in (0, 1):
    assert all(abs(a-b) <= 1 for a, b in zip(pixels[0][x], (128, 255, 128, 191))), pixels[0][:2]

# An empty secondary-contents pass (0 executes, e.g. camera inside a WMO) between an inline world
# pass and the UI/overlay pass must not suppress world effects as an unverified inline pass.
_, empty_sec_log = run(3, quads=True, ao_strength=0, haze=0,
                       test_env={'NORTHLIGHT_TEST_WORLD_INLINE': '1',
                                 'NORTHLIGHT_TEST_EMPTY_SECONDARY_PASS': '1'})
assert 'WORLD_SKIP' not in empty_sec_log, empty_sec_log[-1200:]
assert empty_sec_log.count('WORLD_INJECT boundary=ui') == 1, empty_sec_log[-1200:]

# Interrupt before the first client draw without a learned world or a water draw.
restart_cases = ('discard-alpha', 'discard-load', 'discard-clear', 'discard-store', 'discard-mismatch', 'discard-initial',
                 'discard-draw', 'discard-dynamic', 'discard-mask',
                 'color', 'bias', 'blend-constants', 'depth', 'secondary', 'partial', 'extension', 'missing', 'layout',
                 'dependency', 'color-load', 'depth-load', 'stencil-load', 'conditional', 'feedback')
restart_calls = []
restart_views = []
for case in restart_cases:
    view = 'color' if case in ('bias', 'discard-alpha', 'discard-clear', 'discard-load') else case if case in ('color', 'depth') else None
    env = {'NORTHLIGHT_TEST_RESTART': case, 'NORTHLIGHT_TEST_WORLD_DIRECT': '1'}
    if case == 'discard-dynamic':
        env['NORTHLIGHT_TEST_DYNAMIC_DEPTH'] = '1'
    restart_views.append(view)
    restart_calls.append((3, dict(quads=True, water_snapshot=0, tideglass_surface=0, water_view=view, test_env=env)))
for case, view, (pixels, log) in zip(restart_cases, restart_views, run_parallel(restart_calls)):
    if case == 'blend-constants':
        assert 'RESTART_TEST reason=blend-constants missing=0x10' in log, log[-800:]
    if case in ('discard-clear', 'discard-draw', 'discard-mismatch'):
        reason = {'discard-clear': 'ok', 'discard-draw': 'stencil-store',
                  'discard-mismatch': 'stencil-load'}[case]
        assert f'RESTART_TEST reason={reason} ' in log, (case, log[-800:])
    if view:
        expected = (191, 128, 64, 255) if view == 'color' else (0, 0, 96, 255)
        for y, row in enumerate(pixels):
            for x, pixel in enumerate(row):
                target = (0, 0, 255, 255) if 8 <= x < 24 and 8 <= y < 24 else expected
                assert all(abs(a - b) <= 1 for a, b in zip(pixel, target)), (case, x, y, pixel)

# The first terrain draw and the indexed UI draw use distinct shader identities.
manifest = shaders / 'manifest.txt'
original = manifest.read_bytes()
try:
    manifest.write_bytes(original + b'record abc vertex vs_3_0 quad.vert.spv\nname TerrainFixture:0\n'
                          b'record def vertex vs_3_0 restart.vert.spv\nname UI:0\n')
    run(3, quads=True, water_snapshot=0, tideglass_surface=0, water_view='color',
        test_env={'NORTHLIGHT_TEST_RESTART': 'state', 'NORTHLIGHT_TEST_WORLD_DIRECT': '1',
                  'NORTHLIGHT_TEST_DYNAMIC_DEPTH': '1'})
finally:
    manifest.write_bytes(original)

compile_hdr_fixture(layer.glslang(None), fp.REPO, shaders)


def hdr_presentation_frame(profile):
    run(0, hdr_presentation=profile)
    image = out / f'hdr-{profile}.bgra'
    suffix = '.bgra.pq10' if profile.endswith('-pq') else '.bgra.fp16'
    return image.read_bytes(), image.with_suffix(suffix).read_bytes()


check_hdr_fixture(hdr_presentation_frame, W, H)
check_stock_hdr(hdr_presentation_frame, W, H)

# Stock-client installs can share the Native Vulkan quality profile beside the executable.
profile_root = out / 'shared-quality'
profile_layer = profile_root / 'northlight'
stage_layer(fixture_dir, profile_layer)
pixels, log = run(3, directory=profile_layer, settings_root=profile_root, quality={'Effects': 0})
assert 'QUALITY shared profile preset=Quality' in log and 'VULKAN world effects disabled' in log, log[-1200:]
assert all(p == WHITE for row in pixels for p in row), 'shared Effects=0 changed the frame'

# Marker: the pass with five secondaries is taken for the world pass; magenta 160x160 at 48,48.
pixels, log = run(1)
assert 'MARKER first injection after world pass' in log and 'executes=5' in log, log[-600:]
assert pixels[100][100] == MAGENTA and pixels[48][48] == MAGENTA and pixels[H - 1][207] == MAGENTA

# Settings overlay: the layer records one clipped quad list onto an offscreen "swapchain" image through the
# present-time recording path (settings_overlay.inl); the fixture exe checks the read-back and the layer logs it.
# The app's own frame stays untouched.
pixels, log = run(0, overlay_draw=True)
selftest = re.search(r'OVERLAY selftest covered=(\d+) uncovered=(\d+) clippedOut=(\d+)', log)
assert selftest, log[-800:]
assert tuple(map(int, selftest.groups())) == (512, 128 * 64 - 512, 0), selftest.group(0)
assert all(p == WHITE for row in pixels for p in row), 'the overlay selftest changed the frame'

# First run: the shared settings files are created beside the (test) settings root, with D3D9 factory content.
fresh_root = out / 'fresh-settings-root'
if fresh_root.exists():
    shutil.rmtree(fresh_root)
fresh_pixels, log = run(1, directory=fixture_dir, settings_root=fresh_root, write_quality=False)
assert 'SETTINGS created northlight-quality.ini' in log and 'SETTINGS created northlight-renderer.ini' in log, log[-800:]
assert (fresh_root / 'northlight-quality.ini').read_text(encoding='ascii').count('Preset=Quality') == 1
assert (fresh_root / 'northlight-renderer.ini').is_file()
assert 'GATE evidence=none accepted=AO and bloom, Sky, haze, celestial and colour, Fog and atmosphere, Directional shadows' in log, log[-800:]
assert fresh_pixels[47][47] == WHITE and fresh_pixels[100][208] == WHITE and fresh_pixels[10][300] == WHITE

# Diagnostics=0 leaves the per-object, repeated trace and timing lines out of the log. Startup, settings and one-off lines stay.
TRACES = ('PIPELINE ', 'PIPELINE_LAYOUT ', 'RENDER_PASS ', 'FRAMEBUFFER ', 'IMAGE ', 'EFFECTS gpu ms ', 'PACING ')
_, quiet_log = run(3, True, quality={'Diagnostics': 0})
_, traced_log = run(3, True, quality={'Diagnostics': 1})
quiet, traced = ([line.split('] ', 1)[-1] for line in text.splitlines()] for text in (quiet_log, traced_log))
for prefix in TRACES:
    assert any(line.startswith(prefix) for line in traced), f'Diagnostics=1 lost the {prefix}lines'
    assert not any(line.startswith(prefix) for line in quiet), f'Diagnostics=0 still logs {prefix}lines'
for text in ('LAYER VK_LAYER_NORTHLIGHT loaded', 'QUALITY shared profile', 'CONTACTAO first injection', 'DEVICE destroy'):
    assert text in quiet_log, f'Diagnostics=0 dropped {text}'

# An old northlight.debug.ini with feature keys, and no shared files: the files are created, the old values do nothing.
old_root = out / 'old-ao-ini'
if old_root.exists():
    shutil.rmtree(old_root)
old_layer = old_root / 'northlight'
stage_layer(fixture_dir, old_layer)
(old_layer / 'northlight.debug.ini').write_text('aomethod = 3\nstaticshadows = 125\n', encoding='ascii')
_, log = run(3, directory=old_layer, settings_root=old_root, write_quality=False)
assert (old_root / 'northlight-quality.ini').is_file() and (old_root / 'northlight-renderer.ini').is_file(), log[-800:]
assert 'northlight.debug.ini: ignored (not a diagnostic setting): aomethod' in log, log[-800:]
assert 'northlight.debug.ini: ignored (not a diagnostic setting): staticshadows' in log, log[-800:]
assert re.search(r'CONTACTAO settings:.* aomethod=(?!3\b)\d', log) and 'STATICSUN active' not in log, log[-1600:]


# Contact AO with the fallback projection (no per-draw data here): darkens the background around the
# nearer box, leaves open background, the box face and the sky alone.
def luma(p):
    return min(p[:3])


def ring(pixels, inner, outer):
    """Background pixels whose distance to the box is in [inner, outer] (Chebyshev), below the sky."""
    x0, y0, x1, y1 = BOX
    for y in range(SKY_ROWS + outer, H):
        for x in range(W):
            d = max(x0 - x, x - (x1 - 1), y0 - y, y - (y1 - 1))
            if inner <= d <= outer:
                yield pixels[y][x]


((ao_pixels, ao_log), (ao_200, _), (ao_0, _),
 (masked_pixels, masked_log), (unmasked_pixels, _),
 (copy_pixels, copy_log), (depth_pixels, depth_log),
 (grid_pixels, grid_log), (mask_view, _), (color_only_pixels, _), (recreate_mask, _)) = run_parallel([
    (3, dict(live_projection=0)),
    (3, dict(live_projection=0, ao_strength=200)),
    (3, dict(live_projection=0, ao_strength=0)),
    (3, dict(quads=True, live_projection=0, ao_strength=200)),
    (3, dict(quads=True, live_projection=0, ao_strength=200, masks=0)),
    (3, dict(live_projection=0, ao_strength=200, ao_debug=8)),
    (2, {}),
    (4, {}),
    (3, dict(quads=True, live_projection=0, ao_debug=6)),
    (3, dict(color_only=True)),
    (3, dict(quads=True, recreate=True, live_projection=0, ao_debug=6)),
])
assert 'CONTACTAO first injection after world pass' in ao_log and 'executes=5' in ao_log, ao_log[-600:]
assert 'EFFECTHOST freed 1 frame(s) with view' in ao_log, 'the effect host did not free its frame with the world views'
# The effect host timed each pass and logged the times when the device went.
timing = [line for line in ao_log.splitlines() if 'EFFECTS gpu ms per pass (device destroyed, 1 world passes)' in line]
assert timing, ao_log[-800:]
times = {name: float(ms) for name, ms in (item.rsplit(' ', 1) for item in timing[0].split(': ', 1)[1].split(', '))}
print(f'pass times (ms): {times}')
assert set(times) == {'ao masks', 'pre-ao copy', 'ao', 'ao filter', 'ao composite'}, times
assert all(0 <= ms < 50 for ms in times.values()), times
# The fixture never presents, so its only frame is reported when the device goes. Overlapping stages count once.
window = re.findall(r'PACING gpu stages present=0 frames=1 measured=1 incomplete=0 missing=0 \(device destroyed\) .* all stages ([\d.]+) \((\d+)\)'
                    r' \| dropped recordings=0 untimed stages=0', ao_log)
assert len(window) == 1 and int(window[0][1]) == len(times), [line for line in ao_log.splitlines() if 'PACING' in line]
assert 0 < float(window[0][0]) <= sum(times.values()) + .001 * len(times), (window, times)
sky = [p for row in ao_pixels[:SKY_ROWS - 8] for p in row]
assert all(p == WHITE for p in sky), f'sky darkened: min {min(map(luma, sky))}'
near_box = min(map(luma, ring(ao_pixels, 1, 6)))
open_ground = min(luma(ao_pixels[y][x]) for y in range(H - 20, H) for x in range(8))
box_face = min(luma(ao_pixels[y][x]) for y in range(BOX[1] + 16, BOX[3] - 16) for x in range(BOX[0] + 16, BOX[2] - 16))
print(f'contact AO: next to the box {near_box}, open background {open_ground}, box face {box_face}')
assert near_box <= 245, 'no occlusion next to the nearer box'   # 239 on an RTX 3080: subtle by design
assert open_ground >= 250 and box_face >= 250, 'flat surfaces were darkened'
assert all(p[0] == p[1] == p[2] and p[3] == 255 for row in ao_pixels for p in row), 'AO tinted the colour'

# Strength scales it: 200 percent is darker, 0 percent is a no-op.
stronger = min(map(luma, ring(ao_200, 1, 6)))
print(f'contact AO at 200 percent: next to the box {stronger}')
assert stronger <= near_box - 8, 'AO strength has no effect'
assert all(luma(p) >= 254 for row in ao_0 for p in row), 'strength 0 still darkened the frame'

# Masks: the effect quad (left half) and the water quad (right half) keep AO off the ring around the box.
assert 'class=fixedfunction' in masked_log and 'class=liquid' in masked_log, 'quad pipelines not classified'
assert 'MASKS no variant' not in masked_log, masked_log[-1500:]
assert 'water=1 effect=1' in masked_log, [line for line in masked_log.splitlines() if 'MASKS' in line]
masked = min(map(luma, ring(masked_pixels, 1, 6)))
print(f'contact AO with the masks: next to the box {masked}')
assert masked >= 254, 'AO darkened pixels under the effect or water quad'
assert all(p == WHITE for row in masked_pixels for p in row), 'the quads or the masks changed the frame'

# Without the masks the same frame is darkened again.
assert min(map(luma, ring(unmasked_pixels, 1, 6))) <= near_box, 'masks=0 still kept AO off'

# The effect host's scene copy (debug 8): AO at 200 percent, then the copy taken before it put back. The
# frame comes out unchanged only if the copy holds the scene.
assert 'scene copy back ' in copy_log, copy_log[-800:]
assert all(p == WHITE for row in copy_pixels for p in row), 'the scene copy did not restore the frame'

# The depth inset (mode 2) through the host: raw depth in red, (1 - depth) * 40 in blue; background at .9.
assert 'DEPTHVIEW first injection after world pass' in depth_log, depth_log[-600:]
inset = depth_pixels[48 + 40][48 + 40]   # uv (.5, .89): background below the box
print(f'depth inset: {inset}')
assert inset[0] == 255 and inset[1] == 0 and 228 <= inset[2] <= 231 and inset[3] == 255, inset
assert depth_pixels[47][47] == WHITE and depth_pixels[48 + H // 4][48 + W // 4] == WHITE

# The world grid (mode 4) runs through the host; without a client camera it draws nothing.
assert 'WORLDGRID first injection after world pass' in grid_log, grid_log[-600:]
assert all(p == WHITE for row in grid_pixels for p in row), 'the grid drew without a camera'

# The mask view (debug 6): red effect coverage on the left, blue water on the right, nothing in the sky.
assert mask_view[150][40] == (0, 0, 255, 255), mask_view[150][40]
assert mask_view[150][280] == (255, 0, 0, 255), mask_view[150][280]
assert mask_view[10][40] == (0, 0, 0, 255) and mask_view[10][280] == (0, 0, 0, 255)
# Only explicit marker mode may paint a colour-only render pass.
assert all(pixel == WHITE for row in color_only_pixels for pixel in row), 'AO modified a pass without depth'

# Build mask variants on two devices and render again after destroying the first.
assert recreate_mask[150][40] == (0, 0, 255, 255) and recreate_mask[150][280] == (255, 0, 0, 255)

# A recessed strip is a concave receiver for every matched AO kernel. Exercise
# both VBAO shader tables, including the fused bounce path without world data.
_ao_cases = [(m, q, False) for m in range(6) for q in range(3)]
_ao_cases.append((0, 0, True))
_ao_cases.extend((5, q, True) for q in range(3))
_grooves = {}
for (method, quality, bounce), (edited, log) in zip(
        _ao_cases,
        run_parallel([(3, dict(ao_method=m, ao_quality=q, ao_strength=200, ao_groove=True, haze=0,
                               world_ready=0 if b else None)) for m, q, b in _ao_cases])):
    expected = f'CONTACTAO path=matched method={method} quality={quality} bounce={0.12 if bounce else 0:.2f}'
    assert expected in log, (expected, log[-1200:])
    assert 'path=matched (see EFFECTHOST' not in log, (method, quality)
    groove = bytes(luma(p) for row in edited[81:112] for p in row[154:166])
    assert min(groove) < 245, (method, quality, bounce)
    assert all(p == WHITE for row in edited[:SKY_ROWS - 2] for p in row), (method, quality)
    assert all(p[3] == 255 for row in edited for p in row), (method, quality)
    assert all(p[0] == p[1] == p[2] for row in edited for p in row), f'D3D9 AO tinted the colour {(method, quality)}'
    if method == 5:
        for key, reference in _grooves.items():
            if key[2] == bounce:
                assert sum(abs(a - b) > 1 for a, b in zip(groove, reference)) > 10, (
                    'VBAO duplicated an existing method or quality', quality, bounce, key)
        print(f'VBAO quality={quality} bounce={bounce}: distinct groove, minimum luma {min(groove)}')
    _grooves[method, quality, bounce] = groove

_actor_neg = ((0, 0), (1, 0), (4, 0), (5, 0), (3, 1))
((bounce_edited, bounce_log), (_, no_bounce_log),
 (_, actor_m3_log), (_, actor_m2_log), (_, actor_bounce_log),
 *actor_neg_results,
 (groove_100, _), (groove_200, _), (groove_0, groove_0_log),
 (matched_mask_pixels, matched_mask_log), (matched_copy_pixels, matched_copy_log),
 (_, attach_only_log), (mask, mask_log), (inline_mask, inline_mask_log), (indirect, indirect_log)) = run_parallel([
    (3, dict(ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0, world_ready=0)),
    (3, dict(ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)),
    (3, dict(actor_scene=True, ao_method=3, ao_quality=0, ao_strength=200)),
    (3, dict(actor_scene=True, ao_method=2, ao_quality=0, ao_strength=200)),
    (3, dict(actor_scene=True, ao_method=3, ao_quality=0, ao_strength=200, world_ready=0)),
    *((3, dict(actor_scene=True, ao_method=m, ao_quality=q, ao_strength=200)) for m, q in _actor_neg),
    (3, dict(ao_method=3, ao_quality=1, ao_strength=100, ao_groove=True, haze=0)),
    (3, dict(ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)),
    (3, dict(ao_method=3, ao_quality=1, ao_strength=0, ao_groove=True, haze=0)),
    (3, dict(quads=True, live_projection=0, ao_strength=200)),
    (3, dict(live_projection=0, ao_strength=200, ao_debug=8)),
    (3, dict(attachment_only_view=True, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)),
    (3, dict(actor_scene=True, ao_debug=9, recreate=True)),
    (3, dict(actor_scene=True, ao_debug=9, reuse_world='submitted', world_inline=True)),
    (3, dict(actor_scene='indirect', ao_debug=9, recreate=True)),
])
# No verified world: the bounce term is on. The fixture has no coloured neighbour, so only the log, darkening and alpha are checked.
assert 'CONTACTAO path=matched method=3 quality=1 bounce=0.12' in bounce_log, bounce_log[-1200:]
assert min(luma(p) for row in bounce_edited[81:112] for p in row[154:166]) < 245
assert all(p[3] == 255 for row in bounce_edited for p in row)
assert 'bounce=0.00' in no_bounce_log, no_bounce_log[-1200:]

# Actor AO runs for method 3 quality 0, and method 2 quality 0 when radius < 3 (default 2); see src/core/ao_actor_policy.h.
assert 'AOACTOR active path=matched' in actor_m3_log, actor_m3_log[-1200:]
assert 'AOACTOR active path=matched' in actor_m2_log, actor_m2_log[-1200:]
assert 'AOACTOR active' in actor_bounce_log and 'bounce=0.12' in actor_bounce_log, actor_bounce_log[-1200:]
for (method, quality), (_, log) in zip(_actor_neg, actor_neg_results):
    assert 'CONTACTAO path=matched' in log and 'AOACTOR active' not in log, (method, quality, log[-1200:])

# Strength scales it; ContactAO 0 is a no-op.
lumas = {100: min(luma(p) for row in groove_100[81:112] for p in row[154:166]),
         200: min(luma(p) for row in groove_200[81:112] for p in row[154:166])}
print(f'D3D9 AO groove luma: {lumas}')
assert lumas[200] < lumas[100], lumas
assert all(p == WHITE for row in groove_0 for p in row), 'D3D9 AO at strength 0 changed the frame'
assert 'CONTACTAO path=matched' not in groove_0_log, groove_0_log[-1200:]

# Masks keep the D3D9 AO off the ring around the box.
assert 'CONTACTAO path=matched' in matched_mask_log and 'water=1 effect=1' in matched_mask_log, matched_mask_log[-1500:]
assert min(map(luma, ring(matched_mask_pixels, 1, 6))) >= 254, 'D3D9 AO darkened pixels under the effect or water quad'
assert all(p == WHITE for row in matched_mask_pixels for p in row), 'the quads or the masks changed the frame (matched)'

# Matched debug 8: the scene copy put back leaves the frame unchanged.
assert 'scene copy back ' in matched_copy_log, matched_copy_log[-800:]
assert all(p == WHITE for row in matched_copy_pixels for p in row), 'the matched scene copy did not restore the frame'

# Depth, normal, mask and fog views must survive without an AO target.
# The raw view must survive without a filtered image.
refused = {v: 'matched ao raw' for v in (2, 3, 6, 7)}
refused[5] = 'matched ao filtered'
debug_views = {}
for view, (pixels, log) in zip(
        range(1, 8),
        run_parallel([(3, dict(ao_strength=200, ao_debug=v, haze=0,
                               test_env={'NORTHLIGHT_TEST_REFUSE_TARGET': refused[v]} if v in refused else {},
                               **(dict(ao_groove=True) if v in (1, 4, 5) else dict(quads=True, live_projection=0))))
                      for v in range(1, 8)])):
    assert 'CONTACTAO a pass could not be recorded' not in log, (view, log[-1200:])
    if view in refused:
        assert f'target {refused[view]} refused' not in log, (view, log[-1200:])
    assert any(p != WHITE for row in pixels for p in row), f'debug view {view} left the plain scene'
    debug_views[view] = pixels
assert len({str(v) for v in debug_views.values()}) == 7, 'two AO debug views drew the same image'

# Attachment-only view (no sampled world colour, not full SDR): no pre-AO copy, so no AO and no failure log.
assert 'path=matched' not in attach_only_log and 'CONTACTAO a pass could not be recorded' not in attach_only_log, attach_only_log[-1200:]

# Native fragment discard and strict depth equality bound actor ownership.
assert mask[96][230] == WHITE and mask[130][230] == WHITE, (mask[96][230], mask[130][230])
assert mask[105][230] == BLACK, 'alpha-tested actor coverage escaped its material'
assert mask[112][230] == BLACK, 'actor mask ignored the final depth'
assert mask[96][48] == BLACK and mask[35][230] == BLACK, 'rigid or sky pixels entered the actor mask'
assert 'actor mask view' in mask_log, mask_log[-1200:]
# An inline world pass can rely on the draw records the primary bound before it began.
assert 'actor mask view' in inline_mask_log, inline_mask_log[-1200:]
assert inline_mask[96][230] == WHITE and inline_mask[130][230] == WHITE, 'an inline world pass lost its actors from the mask'
assert inline_mask[105][230] == BLACK and inline_mask[96][48] == BLACK, 'inline actor mask ignored its material or bounds'
assert 'AOACTOR indirect replay batches=1' in indirect_log, indirect_log[-1200:]
assert indirect[96][230] == WHITE and indirect[130][230] == WHITE, 'missing indirect actor'
assert all(indirect[y][x] == BLACK for y, x in ((105, 230), (112, 230), (96, 48), (96, 112), (96, 280))), (
    'indirect replay ignored alpha, final depth, rigid ownership, the legacy zero record or GPU draw count')
_actor_ao_pairs = [(scene, method) for scene in ('direct', 'indirect') for method in (2, 3)]
_actor_ao_res = run_parallel([
    item for scene, method in _actor_ao_pairs for item in (
        (3, dict(actor_scene=scene, ao_method=method, masks=0, ao_strength=200)),
        (3, dict(actor_scene=scene, ao_method=method, ao_strength=200)),
    )
])
for idx, (scene, method) in enumerate(_actor_ao_pairs):
    baseline, log = _actor_ao_res[idx * 2]
    assert 'AOACTOR active' not in log, log[-1200:]
    corrected, log = _actor_ao_res[idx * 2 + 1]
    assert f'AOACTOR active path=matched method={method} draws=1' in log and 'actor ao prepare' in log, log[-1200:]
    recovered = sum(luma(corrected[y][x]) > luma(baseline[y][x]) for y in range(90, 139) for x in range(214, 247))
    print(f'{scene} actor AO method={method}: {recovered} brighter pixels near the silhouette')
    assert recovered > 0, (scene, method)
    assert all(a[3] == b[3] for row_a, row_b in zip(baseline, corrected) for a, b in zip(row_a, row_b)), (scene, method)

# AO also opens a host frame on a partial pass. Reusing its views for a full pass must
# produce the same pixels as starting with that full pass, including on its left half.
options = dict(directory=fixture_dir, haze_scene='level', ao_strength=100, haze=100)
((expected, _), (area_pixels, _), (layouts_pixels, layouts_log),
 (_, sec1_log), (_, other_fb_log), (_, destroyed_fb_log),
 (plain, _), (inline_pixels, inline_log)) = run_parallel([
    (3, options),
    (3, dict(reuse_world='area', **options)),
    (3, dict(reuse_world='layouts', **options)),
    (3, dict(world_secondaries=1, **options)),
    (3, dict(world_secondaries=1, reuse_world='other-framebuffer', **options)),
    (3, dict(world_secondaries=1, reuse_world='destroyed-framebuffer', **options)),
    (0, dict(reuse_world='submitted', world_inline=True, **options)),
    (3, dict(reuse_world='submitted', world_inline=True, **options)),
])
assert area_pixels == expected, 'reusing world attachments changed pixels after switching area'
assert layouts_pixels == expected, 'reusing world attachments changed pixels after switching layouts'
# Some drivers yield identical pixels despite an invalid oldLayout. Verify the two
# recorded layout pairs for these very views after both passes completed on the GPU.
frames = re.findall(r'EFFECTHOST frame over colour view (\w+) depth image (\w+) .*?'
                    r'colour format=\d+ layout=(\d+) depth format=\d+ layout=(\d+): ok=1', layouts_log)
assert len(frames) == 2 and frames[0][:2] == frames[1][:2], frames
assert [frame[2:] for frame in frames] == [('1', '1'), ('5', '3')], frames

# The updated client can draw the world with fewer than 4 secondaries. With nothing learned, a pass covering a
# whole SDR colour + depth framebuffer is learned as the world; once another pass proves itself it is not.
def world_passes(log):
    counts = re.findall(r'EFFECTS gpu ms per pass \(device destroyed, (\d+) world passes\)', log)
    assert len(counts) == 1, counts
    return int(counts[0])
assert world_passes(sec1_log) == 1, 'a full-frame world pass with one secondary lost the world effects'
assert world_passes(other_fb_log) == 1, 'a one-secondary pass was learned as the world after another pass proved itself'
# Destroying the proven framebuffer forgets its pair, so the next world pass is learned again.
assert world_passes(destroyed_fb_log) == 2, 'a destroyed world framebuffer kept the next world pass from being learned'
# A later frame draws the learned world pass inline. The layer's passes run after it, and the overlay pass that follows
# draws with the pipeline, push constants, viewport and scissor bound before the world pass: they must be restored.
assert world_passes(inline_log) == 2, 'the inline world pass did not get the world effects'
mark = [(x, y) for y in range(H * 5 // 100 + 2, H * 25 // 100 - 2) for x in range(W * 5 // 100 + 2, W * 25 // 100 - 2)]
assert plain[mark[0][1]][mark[0][0]][:3] == (0, 255, 0), plain[mark[0][1]][mark[0][0]]
assert all(inline_pixels[y][x] == plain[y][x] for x, y in mark), 'the overlay after an inline world pass drew with the layer\'s state'
# Inside Stormwind the client draws the whole world inline from the first frame on, so no pass with secondaries ever
# shows which framebuffer is the world. An inline WMO or terrain draw has to do that. Models alone must not, since the
# login and character screens draw those.
world_manifest = shaders / 'manifest.txt'
stock_manifest = world_manifest.read_bytes()
try:
    for name, expected in (('MapObjDiffuse_T1', 1), ('TerrainFixture', 1), ('Diffuse_T1', 0)):
        world_manifest.write_bytes(stock_manifest + f'record abc vertex vs_3_0 quad.vert.spv\nname {name}:0\n'.encode('ascii'))
        _, log = run(3, reuse_world='submitted-inline', world_inline=True, **options)
        ran = world_passes(log) if 'world passes)' in log else 0   # the layer logs no total when its effects never ran
        assert ran == expected, f'{name} drawn inline before any world pass was learned: {ran} world passes'
finally:
    world_manifest.write_bytes(stock_manifest)
check_menu_weather_restore()

# Bright-pixel spill from bloom alone on a target with non-opaque alpha.
bloom_options = dict(bloom_scene=True, ao_strength=0, haze=0, rain_lens=0, masks=0)
wide_specs = []
for strength in (2, 0):
    for ao in (0, 100):
        for bloom_on in (0, 1):
            wroot = out / f'wide-bloom-s{strength}-ao{ao}-b{bloom_on}'
            wroot.mkdir(exist_ok=True)
            (wroot / 'northlight-renderer.ini').write_text(
                f'[Renderer]\nHDRPipelineVersion=2\nHDRWideBloom=1\nHDRBloomStrength={strength}\n', encoding='ascii')
            wide_specs.append((strength, ao, bloom_on, wroot))
off_specs = (dict(bloom=1, no_bloom=1), dict(bloom=None, quality={'Effects': 0}))
with_ao = dict(bloom_options, ao_strength=100)
name_options = dict(bloom_scene=True, name_mask=True, quads=True, ao_strength=0, haze=0, rain_lens=0)
bloom_batch = run_parallel([
    (3, dict(bloom_options)),
    (3, dict(bloom=1, **bloom_options)),
    *((3, dict(bloom_options, ao_strength=ao, settings_root=wroot, **({'bloom': 1} if bloom_on else {})))
      for _, ao, bloom_on, wroot in wide_specs),
    *((3, dict(off, **bloom_options)) for off in off_specs),
    (3, dict(with_ao)),
    (3, dict(bloom=1, **with_ao)),
    (3, dict(quality={'NameMask': 1}, **name_options)),
    (3, dict(bloom=1, quality={'NameMask': 1}, **name_options)),
    (3, dict(bloom=1, quality={'NameMask': 0}, **name_options)),
    (3, dict(bloom=1, quality={'NameMask': 1, 'NameMaskDebug': 1}, **name_options)),
])
(dry_frame, dry_log), (bloom_frame, bloom_log) = bloom_batch[0], bloom_batch[1]
wide_results = bloom_batch[2:2 + len(wide_specs)]
off_results = bloom_batch[2 + len(wide_specs):2 + len(wide_specs) + len(off_specs)]
(ao_dry_frame, _), (ao_bloom_frame, ao_bloom_log) = bloom_batch[-6], bloom_batch[-5]
(dry_names, dry_names_log), (masked, masked_log), (unmasked, unmasked_log), (debug, debug_log) = bloom_batch[-4:]

assert 'CONTACTBLOOM active' in bloom_log and 'CONTACTBLOOM active' not in dry_log, (bloom_log[-1200:])
assert 'CONTACTBLOOM active path=matched' in bloom_log, bloom_log[-1200:]
assert bloom_frame[88][109][0] > dry_frame[88][109][0] + 1, ('bright emitter did not spill')
assert bloom_frame[88][120] == dry_frame[88][120], ('white source exceeded SDR white')
assert bloom_frame[88][205:227] == dry_frame[88][205:227], ('sub-threshold emitter produced bloom')
assert bloom_frame[20] == dry_frame[20], ('bloom reached distant background')
assert all(after[3] == before[3] == 96
           for after_row, before_row in zip(bloom_frame, dry_frame)
           for after, before in zip(after_row, before_row)), ('bloom changed world alpha')
assert 'ao masks' not in bloom_log, ('bloom alone must not allocate or render depth masks')
# The stock client uses the shared wide kernel with SDR highlights. Drive
# both the single-copy and post-AO paths through the real renderer settings.
for idx in range(0, len(wide_specs), 2):
    strength, ao, _, _ = wide_specs[idx]
    base, _ = wide_results[idx]
    wide, wide_log = wide_results[idx + 1]
    if not strength:
        assert wide == base and 'CONTACTBLOOM active' not in wide_log
        continue
    assert 'CONTACTBLOOM active path=matched wide=1' in wide_log, wide_log[-1200:]
    assert wide[88][103][0] > base[88][103][0], 'wide halo missing beyond the compact footprint'
    assert wide[88][120] == base[88][120] and wide[88][216] == base[88][216]
    assert all(a[3] == b[3] for row_a, row_b in zip(wide, base) for a, b in zip(row_a, row_b))

# NoBloom and Effects=0 each switch it off: no log line, the dry frame.
for off, (off_frame, off_log) in zip(off_specs, off_results):
    assert 'CONTACTBLOOM' not in off_log, (off, off_log[-1200:])
    assert off_frame == dry_frame, (off, 'bloom halo present')


def weighted_luma(pixel):
    return 0.0722 * pixel[0] + 0.7152 * pixel[1] + 0.2126 * pixel[2]


# The matched path's halo: at least +4 in luma within 4 px of the bright emitter, which starts at x=112 on row 88.
halo = max(weighted_luma(bloom_frame[88][x]) - weighted_luma(dry_frame[88][x]) for x in range(108, 112))
assert halo >= 4, f'matched bloom halo {halo:.1f} < 4 in luma within 4 px'
# With AO on, the matched bloom samples the pre-AO scene copy and composites after AO (bloom #2): the halo and
# its far-field limit hold there too.
assert 'CONTACTBLOOM active path=matched' in ao_bloom_log and 'CONTACTAO' in ao_bloom_log, ao_bloom_log[-1200:]
halo = max(weighted_luma(ao_bloom_frame[88][x]) - weighted_luma(ao_dry_frame[88][x]) for x in range(108, 112))
assert halo >= 4, f'matched bloom with AO: halo {halo:.1f} < 4 in luma within 4 px'
assert ao_bloom_frame[20] == ao_dry_frame[20], 'matched bloom with AO reached distant background'

# World names (AoBloom name mask): a dark, depth-writing, alpha-blended fixed-function quad over pixels 96..120 x 72..104,
# right beside the bright emitter (x 112..128 of the bloom scene). Names keep the game's colour: AO, bloom and the
# other layer effects skip them.
name_region = [(x, y) for y in range(76, 100) for x in range(98, 118)]
assert 'CONTACTBLOOM' not in dry_names_log and 'NAMEMASK active' not in dry_names_log, dry_names_log[-1200:]
assert 'CONTACTBLOOM active path=matched' in masked_log and 'NAMEMASK active path=matched' in masked_log, masked_log[-1500:]
assert all(masked[y][x] == dry_names[y][x] for x, y in name_region), 'NameMask=1 let bloom change the name pixels'
assert 'NAMEMASK active' not in unmasked_log, unmasked_log[-1500:]
halo = max(weighted_luma(unmasked[88][x]) - weighted_luma(dry_names[88][x]) for x in range(112, 118))
assert halo >= 1, f'NameMask=0 left the name pixels without bloom (halo {halo:.1f})'
assert unmasked[88][140] == masked[88][140], 'NameMask changed pixels outside the name'
b, g, r, _ = debug[88][108]
assert r > g + 40 and b > g + 40, f'NameMaskDebug did not tint the name magenta: {(b, g, r)}'
assert debug[20] == masked[20], 'NameMaskDebug changed pixels outside the name'

# The version.dll loader stub, as installed in the client folder: the exe beside version.dll and
# northlight/, no layer or Northlight configuration. Keep the driver's selection filters
# so both sides of the byte comparison run on the same adapter on multi-GPU hosts.
sys.path.insert(0, str(fp.REPO / 'scripts'))
import package_vulkan_layer as package  # noqa: E402
client = out / 'stub-client'
if client.exists():
    shutil.rmtree(client)
(client / 'northlight').mkdir(parents=True)
package.build_stub(client)
for name in package.LAYER_FILES:
    (client / 'northlight' / name).write_bytes((layer_dir / name).read_bytes())
(client / exe.name).write_bytes(exe.read_bytes())
shutil.copytree(shaders, client / 'VulkanShaders')
env = {k: v for k, v in os.environ.items()
       if k in ('VK_LOADER_DRIVERS_SELECT', 'VK_LOADER_DRIVERS_DISABLE') or
       (not k.startswith(('NORTHLIGHT_', 'VK_')) and k != 'GX_VULKAN_SHADERS')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'
image = client / 'frame.bgra'
result = subprocess.run([str(client / exe.name), str(image)], cwd=client, env=env, capture_output=True, text=True, timeout=60)
print(f'stub: {result.stdout.strip()} {result.stderr.strip()}')
assert result.returncode == 0, f'stub run exited {result.returncode}'
log = (client / 'northlight' / 'northlight.vulkan.log').read_text(encoding='utf-8', errors='replace')
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'marker=3' in log, log[:400]
assert 'CONTACTAO first injection after world pass' in log, log[-600:]
data = image.read_bytes()
pixels = [[tuple(data[(y * W + x) * 4:(y * W + x) * 4 + 4]) for x in range(W)] for y in range(H)]
stub_ring = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO through the stub: next to the box {stub_ring}')
assert 'CONTACTBLOOM active' in log, 'the stub did not load Contact Bloom by default'
# The stub client has no verified world: the environment run takes the same bounce.
default_frame, default_log = run(3, bloom=1, world_ready=0)
device_pattern = r'DEVICE .*? vendor=(\w+) device=(\w+) driver=(\w+)'
stub_device = re.findall(device_pattern, log)
default_device = re.findall(device_pattern, default_log)
assert stub_device and stub_device == default_device, (stub_device, default_device)
assert pixels == default_frame, 'the stub run differs from the environment run'

vk_validation.check_logs(validation_logs)
