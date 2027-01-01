"""Offscreen Vulkan GPU checks for the Fog and atmosphere slice: spell fog folded into stock translucent shaders."""
from concurrent.futures import ThreadPoolExecutor
import os
import subprocess
from pathlib import Path

import northlight_paths as fp
import build_vulkan_layer as layer


def _fnv1a64(code):
    checksum = 14695981039346656037
    for byte in code:
        checksum = ((checksum ^ byte) * 1099511628211) & 0xffffffffffffffff
    return checksum


def _near(a, b):
    # The fog atlas reprojects its history on a second recording; half-float rounding moves a level by at most one.
    return len(a) == len(b) and all(abs(x - y) <= 1 for x, y in zip(a, b))


def _frames_near(a, b):
    return all(_near(p, q) for row, control in zip(a, b) for p, q in zip(row, control))


def compile_spell_fog_consumer(shaders):
    """A particle vertex shader and a stock-shaped Combiners_Mod pixel shader. The manifest names them CDiffuse_T1:0 and
    Combiners_Mod:0, so the layer classes the pipeline as a particle and keeps the pixel module's SPIR-V."""
    for name, source in (('spell_fog_consumer.vert.spv', 'vklayer_spell_fog_consumer.vert'),
                         ('SpellFogStockFallback.spv', 'vklayer_spell_stock_fixture.glsl')):
        subprocess.run([str(layer.glslang(None)), '-V', '-S', 'frag' if name.endswith('Fallback.spv') else 'vert', '--target-env', 'vulkan1.2',
                        '--spirv-val', '-o', str(shaders / name), str(fp.TESTS / source)], check=True, capture_output=True)


def check_spell_fog_gpu(out, shaders, fog_frame, width, height):
    """The layer rewrites the stock fragment module of every admitted translucent pipeline (SpellFogDonor's nlFogSpell is
    imported into a copy of it), draws it with the frame's published medium, and keeps the stock pipeline otherwise."""
    W, H = width, height
    compile_spell_fog_consumer(shaders)
    installed = shaders / 'SpellFogInstalledStock.spv'
    installed.unlink(missing_ok=True)
    if original_fragment := os.environ.get('NORTHLIGHT_TEST_STOCK_SPELL_FRAGMENT'):
        stock_code = Path(original_fragment).read_bytes()
        stock_hash = _fnv1a64(stock_code)
        assert stock_hash == 0xc9cc426dc6d7b5eb, f'unverified stock spell fragment {stock_hash:016x}'
        installed.write_bytes(stock_code)

    # The owning primary publishes the medium; the recorded secondary leased a slot before it. The next recording reuses
    # the lease without a compatible resume and must read zeros.
    options = dict(fogterrain=0, fognoise=0)
    before_lease, _ = fog_frame('level', spell_fog='consumer-layer', **options)
    before_lease_bytes = (out / 'frame-mode3.bgra').read_bytes()
    leased, lease_log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, **options)
    assert 'SPELLFOG stock additive pipeline matched' in lease_log and 'SPELLFOG rewrite refused' not in lease_log, lease_log[-2400:]
    assert 'SPELLFOG fixture additive lease bound slot=0' in lease_log
    assert 'SPELLFOG medium published' in lease_log and 'no compatible LOAD render pass' in lease_log, lease_log[-2800:]
    assert _near((out / 'frame-mode3.bgra.neutral').read_bytes(), before_lease_bytes), 'a reused lease kept the prior medium'
    assert leased[H*3//4][W//4][2] < before_lease[H*3//4][W//4][2], 'the folded draw did not sample its current lease'
    assert _near(leased[H//2][W//2], before_lease[H//2][W//2]), 'the folded draw crossed earlier opaque depth'
    assert _near(leased[H//2][3*W//16], before_lease[H//2][3*W//16]), 'the folded draw crossed the later opaque colour'
    assert _near(leased[H//4][W//4], before_lease[H//4][W//4]), 'the folded draw changed the stock alpha test'
    assert all(a[3] == b[3] for row, control in zip(leased, before_lease) for a, b in zip(row, control))
    simultaneous, log = fog_frame('level', spell_fog='consumer-layer-simultaneous', spell_fog_layer=True, **options)
    assert _frames_near(simultaneous, before_lease) and 'SPELLFOG fixture additive lease bound' not in log
    assert 'SPELLFOG early curve recorded' not in log
    # SpellLayerClasses applies live: with the additive class off the stock pipeline stays bound.
    off, log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, spell_classes=2, **options)
    assert _frames_near(off, before_lease) and 'SPELLFOG fixture additive lease bound' not in log, log[-2400:]
    print('SpellFog layer: the rewritten stock module sampled the published lease; reuse, simultaneous recording and '
          'a disabled class kept the stock output')

    # The updated client records some world draws straight into the primary's world pass. Such a draw has no secondary
    # recording to stamp or lease, so the layer must still give it a frame and a lease (cobweb investigation, 2026-12-19).
    inline_stock, _ = fog_frame('level', spell_fog='consumer-layer-inline', extra_frames=1, **options)
    inline, inline_log = fog_frame('level', spell_fog='consumer-layer-inline', spell_fog_layer=True, extra_frames=1, **options)
    assert 'SPELLFOG stock additive pipeline matched' in inline_log, inline_log[-2400:]
    assert 'SPELLFOG stock additive draw leased' in inline_log, ('a draw recorded in the primary kept the stock pipeline', inline_log[-2400:])
    assert inline[H*3//4][W//4][2] < inline_stock[H*3//4][W//4][2], ('a draw recorded in the primary got no fog', inline_log[-2400:])
    print('SpellFog layer: a draw recorded in the primary command buffer sampled the published lease')

    for blend in (2, 4, 5):
        controls = dict(options, spell_fog_blend=blend)
        unshaded, _ = fog_frame('level', spell_fog='consumer-layer', **controls)
        stock_bytes = (out / 'frame-mode3.bgra').read_bytes()
        shaded, log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, **controls)
        assert f'SPELLFOG stock draw leased blend={blend}' in log and 'SPELLFOG medium published' in log, log[-2400:]
        assert _near((out / 'frame-mode3.bgra.neutral').read_bytes(), stock_bytes), blend
        assert shaded[H*3//4][W//4][:3] != unshaded[H*3//4][W//4][:3], blend
        assert _near(shaded[H//2][W//2], unshaded[H//2][W//2]) and _near(shaded[H//2][3*W//16], unshaded[H//2][3*W//16]), blend
        assert all(a[3] == b[3] for row, control in zip(shaded, unshaded) for a, b in zip(row, control)), blend
    print('SpellFog layer: alpha, modulate and double modulate preserve alpha, depth and stock fallback')


def check_spell_fog_rows(fog_frame, width, height):
    """The folded draw is fogged along the ray of its own screen row, not along the camera's centre ray: in a medium that
    thins above the camera, the same quad loses more light low on the screen than high on it."""
    W, H = width, height
    options = dict(fogterrain=0, fognoise=0, _isolated=True)
    with ThreadPoolExecutor(max_workers=2) as pool:
        f_stock = pool.submit(fog_frame, 'spell-fog-height', spell_fog='consumer-layer', **options)
        f_folded = pool.submit(fog_frame, 'spell-fog-height', spell_fog='consumer-layer-reuse', spell_fog_layer=True, **options)
        (stock, _), (folded, log) = f_stock.result(), f_folded.result()
    assert 'SPELLFOG medium published' in log, log[-2400:]
    x, high, low = W // 4, H * 7 // 18, H * 3 // 4

    def lost(y):
        return sum(a - b for a, b in zip(stock[y][x][:3], folded[y][x][:3]))

    assert lost(low) > 0 and lost(high) > 0, (lost(low), lost(high))
    assert lost(low) > lost(high) + 5, ('the fold ignored the screen row', lost(low), lost(high))
    print('SpellFog layer: the fold follows the fog along its own screen row')


def check_spell_fog_composite(fog_frame, width, height):
    """A flame adds warm light over fog, and the dark web picks up the fog colour."""
    x, y = width // 8, height // 2
    cases = (
        ('level', 1, dict(fogterrain=0, fognoise=0)),
        ('regional-no-profile', 0, dict(regionalfog=1)),
    )
    jobs = [
        (pose, enabled, dict(test_env={'NORTHLIGHT_TEST_FOG_EFFECT': mode}, **({'quads': True} if mode != 'background' else {}), _isolated=True, **options))
        for pose, enabled, options in cases
        for mode in ('background', 'torch', 'web')
    ]
    with ThreadPoolExecutor(max_workers=6) as pool:
        results = list(pool.map(lambda j: fog_frame(j[0], j[1], **j[2]), jobs))
    for idx, (pose, _, _) in enumerate(cases):
        (background, _), (torch, _), (web, _) = results[idx * 3:(idx + 1) * 3]
        fog_pixel, torch_pixel, web_pixel = (frame[y][x] for frame in (background, torch, web))
        assert fog_pixel[0] > 8 and torch_pixel[2] > fog_pixel[2] + 8, (pose, fog_pixel, torch_pixel)
        assert torch_pixel[0] >= fog_pixel[0] - 1, ('the torch cut a hole in blue fog', pose, fog_pixel, torch_pixel)
        assert _near(web_pixel[:3], fog_pixel[:3]), ('the web stayed dark in blue fog', pose, fog_pixel, web_pixel)
    print('Fog GPU: torch light adds over blue fog, and the dark web picks up fog colour in both media')


def check_spell_fog_flame(fog_frame, width, height):
    """A bright flame still has a warm core after both per-draw fog and the world fog pass."""
    options = dict(fogterrain=0, fognoise=0, _isolated=True)
    background = dict(NORTHLIGHT_TEST_FOG_EFFECT='background')
    flame = dict(background, NORTHLIGHT_TEST_SPELL_FOG_FLAME='1')
    with ThreadPoolExecutor(max_workers=3) as pool:
        f_stock = pool.submit(fog_frame, 'level', 0, spell_fog='consumer-layer', test_env=flame, **options)
        f_fogged = pool.submit(fog_frame, 'level', test_env=background, **options)
        f_folded = pool.submit(fog_frame, 'level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, test_env=flame, **options)
        (stock, _), (fogged, _), (folded, log) = f_stock.result(), f_fogged.result(), f_folded.result()
    assert 'SPELLFOG fixture additive lease bound' in log and 'SPELLFOG medium published' in log
    x, y = width // 4, height * 3 // 4
    clear, fog, torch = (frame[y][x] for frame in (stock, fogged, folded))
    assert clear[2] > 120 and fog[0] > 100, (clear, fog)
    assert torch[2] - fog[2] >= clear[2] * 0.6, ('fog erased the flame core', clear, fog, torch)
    assert torch[0] >= fog[0] - 1, ('the flame cut a hole in the fog', clear, fog, torch)
    print('Fog GPU: dense fog retains the warm core of a folded flame')


def _count(a, b):
    return sum(p != q for row, control in zip(a, b) for p, q in zip(row, control))


def _red(frame, sky_rows):
    return sum(px[2] for row in frame[sky_rows:] for px in row)


def check_fog_gpu(out, fixture_dir, run, width, height, sky_rows, write_world_geometry):
    """Compare fog settings on a device. Each parallel render uses a private slot and settings."""
    import concurrent.futures as futures
    import struct
    W, H = width, height

    def frame(pose, enabled=1, **options):
        return run(3, directory=fixture_dir, haze_scene=pose, ao_strength=0, haze=options.pop('haze', 0), worldfog=enabled,
                   _isolated=True, **options)

    def batch(jobs):
        with futures.ThreadPoolExecutor(6) as pool:
            started = {name: pool.submit(lambda job=job: frame(job[0], job[1], **job[2])) for name, job in jobs.items()}
            return {name: job.result() for name, job in started.items()}

    def lines(log, *keys):
        return [line[line.index(']') + 2:] for line in log.splitlines() if any(key in line for key in keys)]

    # Profile medium keys: the imported ground term scales with FogStrength, and a zero strength or a zero density of the
    # active source (sun by day, moon by night) removes the fog.
    noise = dict(fognoise=0, fogterrain=0)
    results = batch({
        'off': ('noise', 0, dict(noise)),
        'strength0': ('noise', 1, dict(noise, fog_strength=0)),
        'strength05': ('noise', 1, dict(noise, fog_strength=.5)),
        'strength1': ('noise', 1, dict(noise, fog_strength=1)),
        'strength2': ('noise', 1, dict(noise, fog_strength=2)),
        'sun0-day': ('noise', 1, dict(noise, sun_fog_density=0, day_fraction=.5)),
        'sun0-night': ('noise', 1, dict(noise, sun_fog_density=0)),
        'moon0-night': ('noise', 1, dict(noise, moon_fog_density=0)),
    })
    frames = {name: result[0] for name, result in results.items()}
    assert _frames_near(frames['strength0'], frames['off']), 'FogStrength 0 left fog behind'
    levels = [_red(frames[name], sky_rows) for name in ('strength05', 'strength1', 'strength2', 'off')]
    assert levels[3] > levels[0] > levels[1] > levels[2], levels
    assert _frames_near(frames['sun0-day'], frames['off']) and _frames_near(frames['moon0-night'], frames['off'])
    assert not _frames_near(frames['sun0-night'], frames['off']), 'the sun density changed the night medium'
    print('Fog GPU: FogStrength scales the ground term; a zero density of the active source removes the fog')

    # The accepted Fog family applies authored profile strength with evidence disabled.
    root = out / 'fog-profile-settings'
    root.mkdir(exist_ok=True)
    (root / 'celestial-profiles.ini').write_text('[default]\nfog_strength=2\n', encoding='ascii')
    authored, log = frame('noise', settings_root=root, **noise)
    assert 'GATE evidence=none ' in log
    assert _frames_near(authored, frames['strength2']), 'the authored fog strength required evidence'

    # Horizon haze: a valid imported profile replaces it; a regional-only scene still draws it.
    results = batch({
        'imported-100': ('regional', 1, dict(haze=100, regionalfog=0)),
        'imported-0': ('regional', 1, dict(haze=0, regionalfog=0)),
        'regional-100': ('regional-no-profile', 1, dict(haze=100, regionalfog=1)),
        'regional-0': ('regional-no-profile', 1, dict(haze=0, regionalfog=1)),
    })
    assert results['imported-100'][0] == results['imported-0'][0], 'conventional haze was drawn over the imported profile'
    assert _count(results['regional-100'][0], results['regional-0'][0]) > 0, 'a regional-only scene lost its haze'
    print('Fog GPU: haze is dropped under an imported profile and kept in a regional-only scene')

    # Shafts: the sun, the moon and both sources, each darkening behind an occluder; no shadow map, no shafts.
    for stale in (out / 'world-cache' / 'Kalimdor').glob('*.fg3'):
        stale.unlink()
    write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)], [(0, 1, 2, 0), (0, 2, 3, 0)])
    shaft = dict(fognoise=0, fogterrain=0, regionalfog=0, static_shadow_far=0, static_shadows=125)
    results = batch({
        'sun-on': ('static-sun-fog', 1, dict(shaft, godrays=1)),
        'sun-off': ('static-sun-fog', 1, dict(shaft, godrays=0)),
        'moon-on': ('static-sun-fog', 1, dict(shaft, godrays=1, day_fraction=0)),
        'moon-off': ('static-sun-fog', 1, dict(shaft, godrays=0, day_fraction=0)),
        'both-on': ('static-sun-fog', 1, dict(shaft, godrays=1, sky_twilight_overlap=1)),
        'both-off': ('static-sun-fog', 1, dict(shaft, godrays=0, sky_twilight_overlap=1)),
        'unshadowed': ('static-sun-fog', 1, dict(shaft, godrays=1, static_shadows=0)),
        'unshadowed-off': ('static-sun-fog', 1, dict(shaft, godrays=0, static_shadows=0)),
    })
    for name in ('sun', 'moon', 'both'):
        assert _count(results[f'{name}-on'][0], results[f'{name}-off'][0]) > 0, f'{name} shafts left no mark'
    assert 'FOGSHAFTS sources=1 map=primary' in lines(results['moon-on'][1], 'FOGSHAFTS')
    assert 'FOGSHAFTS sources=2 map=primary+moon' in lines(results['both-on'][1], 'FOGSHAFTS'), results['both-on'][1][-1600:]
    assert _count(results['unshadowed'][0], results['unshadowed-off'][0]) == 0, 'shafts drew without a shadow map'
    print('Fog GPU: sun, moon and two-source shafts darken behind the occluder')

    # Froxel atlas: the first recording has no history, a still camera admits it, a 41-yard jump rejects it, and the
    # resolve matches the raymarch.
    results = batch({
        'one': ('noise', 1, dict(noise, fog_strength=1)),
        'four': ('noise', 1, dict(noise, fog_strength=1, extra_frames=3)),
        'jump': ('noise', 1, dict(noise, fog_strength=1, extra_frames=3, test_env={'NORTHLIGHT_TEST_FOG_HISTORY_JUMP': '41'})),
        'raymarch': ('noise', 1, dict(noise)),
    })
    assert [x.split()[-1] for x in lines(results['one'][1], 'FOGFROXELS')] == ['history=0'], results['one'][1][-1200:]
    assert [x.split()[-1] for x in lines(results['four'][1], 'FOGFROXELS')] == ['history=0', 'history=1']
    assert [x.split()[-1] for x in lines(results['jump'][1], 'FOGFROXELS')] == ['history=0', 'history=1', 'history=0']
    assert _frames_near(results['one'][0], results['raymarch'][0]), 'the froxel resolve left the raymarch'
    assert _frames_near(results['one'][0], results['four'][0]) and _frames_near(results['four'][0], results['jump'][0])

    # Fog temporal (regional medium, lamps and GI off): reset on the first recording, accepted after, and a depth change
    # does not leave a ghost: the fourth frame equals a fresh frame at the new depth.
    step = {'NORTHLIGHT_TEST_FOG_DEPTH_STEP': '0.9'}
    results = batch({
        'one': ('regional', 0, dict(regionalfog=1)),
        'four': ('regional', 0, dict(regionalfog=1, extra_frames=3)),
        'abandoned': ('regional', 0, dict(regionalfog=1, extra_frames=1, reuse_world='abandoned-framebuffer')),
        'stepped': ('regional', 0, dict(regionalfog=1, extra_frames=3, test_env=step)),
        'fresh': ('regional', 0, dict(regionalfog=1, test_env=dict(step, NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM='1'))),
    })
    assert lines(results['one'][1], 'FOGTEMPORAL') == ['FOGTEMPORAL reset kind=regional'], results['one'][1][-1200:]
    assert lines(results['four'][1], 'FOGTEMPORAL')[-1] == 'FOGTEMPORAL accepted kind=regional'
    recovered, abandoned_log = results['abandoned']
    # A pass with empty secondaries increments the pass count but never reaches fog.
    frames = lines(abandoned_log, 'EFFECTHOST frame over colour view')
    assert 'FRAMESTATE stats passes=3 ' in abandoned_log and len(frames) == 3, frames
    transitions = lines(abandoned_log, 'FOGTEMPORAL')
    assert transitions == ['FOGTEMPORAL reset kind=regional', 'FOGTEMPORAL accepted kind=regional'], transitions
    assert _frames_near(results['one'][0], recovered), 'abandoning a framebuffer changed the next fog resolve'
    assert _frames_near(results['one'][0], results['four'][0]), 'the fog did not converge on a still camera'
    assert _frames_near(results['stepped'][0], results['fresh'][0]), 'fog temporal ghosted after a depth change'
    assert not _frames_near(results['stepped'][0], results['four'][0])
    print('Fog GPU: froxel history follows the camera; fog temporal converges and does not ghost')

    # Lamp fog: 100 catalogue lamps scatter into the imported and the regional medium.
    catalogue = out / 'world-cache/lights/Kalimdor.fgl'
    records = b''.join(struct.pack('<8fQII', 24 + i % 3, -40 + 80 * (i % 20) / 19, -10 + 20 * (i // 20) / 4, .9, .9, .9, 1, 3, i + 1, 3, 0)
                       for i in range(100))
    catalogue.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 100) + records)
    lamp = dict(catalogue_lamps=0, fognoise=0, catalogue_lamp_limit=100)
    results = batch({
        'imported-off': ('catalogue-fog', 1, dict(lamp, catalogue_fog=0)),
        'imported-on': ('catalogue-fog', 1, dict(lamp, catalogue_fog=1)),
        'regional-off': ('catalogue-fog-regional', 0, dict(lamp, catalogue_fog=0, regionalfog=1)),
        'regional-on': ('catalogue-fog-regional', 0, dict(lamp, catalogue_fog=1, regionalfog=1)),
    })
    for medium in ('imported', 'regional'):
        assert f'CATALOGUEFOG active map=Kalimdor medium={medium}' in lines(results[f'{medium}-on'][1], 'CATALOGUEFOG')
        lit = sum(a[2] > b[2] + 1 for r, t in zip(results[f'{medium}-on'][0], results[f'{medium}-off'][0]) for a, b in zip(r, t))
        assert lit > 20, (medium, lit)
    print('Fog GPU: lamp fog lights both media')

    # Equipment-light fog needs the Fog family: equipment lights alone, under Lights evidence, add no fog glow.
    shaders = out / 'vklayer-shaders'
    equipment = dict(equipment_fog_hash=f'{_fnv1a64((shaders / "model.vert.spv").read_bytes()):016x}', equipment_fog_bank='valid',
                     fognoise=0, catalogue_lamps=0)
    _, lit_log = frame('catalogue-fog', 1, equipment_fog=1, equipment_fog_trace=1, **equipment)
    assert 'STOCKM2FOGLIGHT active map=Kalimdor medium=imported' in lit_log, lit_log[-1600:]
    _, quiet_log = frame('catalogue-fog', 1, equipment_lights=1, **equipment)
    assert 'GATE evidence=Lights ' in quiet_log and 'STOCKM2FOGLIGHT active' not in quiet_log, quiet_log[-1600:]
    print('Fog GPU: equipment-light fog glows under Fog evidence and is inert without it')

    # Spell fog: an additive draw behind regional fog is dimmed without an imported profile and left alone without the
    # evidence; SpellLayerClasses=1 folds the additive class; SpellTrace=2 logs two frames and only with Diagnostics.
    spell = dict(fogterrain=0, fognoise=0, spell_fog='consumer-layer-reuse', spell_fog_layer=True)
    traced = dict(spell, spell_trace=2, extra_frames=3, test_env={'NORTHLIGHT_TEST_SPELL_TRACE_START': '2'})
    results = batch({
        'regional-folded': ('regional-no-profile', 0, dict(spell, regionalfog=1)),
        'regional-stock': ('regional-no-profile', 0, dict(spell, regionalfog=1, spell_classes=2)),
        'regional-silent': ('regional-no-profile', 0, dict(fogterrain=0, fognoise=0, spell_fog='consumer-layer', regionalfog=0)),
        'all': ('level', 1, dict(spell)),
        'additive': ('level', 1, dict(spell, spell_classes=1)),
        'traced': ('level', 1, dict(traced, quality={'Diagnostics': 1, 'RenderProfile': 1})),
        'untraced': ('level', 1, dict(traced, quality={'Diagnostics': 0, 'RenderProfile': 1})),
    })
    assert _count(results['regional-folded'][0], results['regional-stock'][0]) > 0, 'the regional curve did not dim the spell'
    assert 'SPELLFOG stock additive draw leased' not in results['regional-silent'][1], 'spell fog acted without the evidence'
    assert results['additive'][0] == results['all'][0], 'SpellLayerClasses=1 did not fold the additive class'
    traced_frames = {line.split()[1] for line in lines(results['traced'][1], 'SPELLTRACE')}
    assert traced_frames == {'frame=2', 'frame=3'}, traced_frames
    assert not lines(results['untraced'][1], 'SPELLTRACE'), 'SpellTrace logged without Diagnostics'
    print('Fog GPU: spell fog uses the regional curve, SpellLayerClasses=1 folds additive, SpellTrace logs two frames')
