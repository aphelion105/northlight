"""Check which visible liquid pixels the Tideglass passes may treat as water, slime or magma."""
import re
from pathlib import Path
from shutil import copy2
import struct
import zlib

from vklayer_fixture_files import stage_layer

from vklayer_sky_gpu import _write_forever_atmosphere

W, H = 320, 180
WATER, MAGMA, SLIME = 1, 2, 3
SURFACE_INI = '[Water]\nEnable = 1\nSurface = 1\nSlime = 0\nAnimationSeconds = 2.75\nTestRain = 0\n'
# The camera looks along world X from the map origin. Every cell spans the visible part of the pools.
POOLS = ((WATER, -1), (SLIME, -3))
ALL_LIQUIDS = POOLS + ((MAGMA, -2), (SLIME, -2.5))


def write_liquids(path, cells):
    """Each cell is (kind, height[, height at the far edge[, x range[, y range]]])."""
    raw = b''
    for kind, near, *rest in cells:
        far = rest[0] if rest else near
        x0, x1 = rest[1] if len(rest) > 1 else (.5, 90)
        y0, y1 = rest[2] if len(rest) > 2 else (-90, 90)
        raw += struct.pack('<BB13f', 255, kind, -60, x0, y0, near, x1, y0, far, x0, y1, near, x1, y1, far)
    packed = zlib.compress(raw)
    header = struct.pack('<8sQI', b'NLLIQ12', 20 + len(packed), 2)
    directory = b''.join(struct.pack('<BBBQII', 8, x, 31, 20, len(packed), len(raw)) + b'kalimdor' for x in (31, 32))
    path.write_bytes(header + packed + directory)


def check_tideglass_liquids(run, fixture_dir, root):
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    archive = root / 'northlight-liquids-d3d11.bin'
    (root / 'water.ini').write_text(SURFACE_INI, encoding='ascii')
    archive.unlink(missing_ok=True)
    pools, liquids = 'reflection-pools', 'reflection-pools-liquids'
    wait = {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'}

    def frame(scene, surface=1, magma=0, env=None, **options):
        options = dict(directory=layer, haze_scene='tideglass-surface', ao_strength=0, haze=0, depth_max=1) | options
        return run(3, water_scene=scene, tideglass_surface=surface, tideglass_magma=magma,
                   test_env=wait | (env or {}), **options)

    def view(scene, surface=1):
        return frame(scene, surface, 1, {'NORTHLIGHT_TEST_LIQUID_MEDIUM_VIEW': '1'})

    def changed(a, b, box=(0, 0, W, H)):
        return sum(a[y][x] != b[y][x] for y in range(box[1], box[3]) for x in range(box[0], box[2]))

    def share(image, box, colour):
        pixels = [image[y][x][:3] for y in range(box[1], box[3]) for x in range(box[0], box[2])]
        return pixels.count(colour) / len(pixels)

    # Pixel boxes inside the pools and clear of the scenery, and the inspection colours as BGR.
    left, far, slime_front, magma_front = (15, 150, 140, 174), (180, 122, 300, 132), (176, 140, 204, 174), (245, 140, 305, 174)
    half = (W // 2, 0, W, H)
    water_seen, slime_seen, magma_seen, refused = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)

    # Without an archive the water shaders still prove water, but magma and slime share one pair of shaders.
    absent = {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '300'}
    bare, _ = frame(liquids, 0)
    image, log = frame(liquids, env=absent)
    assert 'TIDEGLASS liquid archive unavailable' in log, log[-2400:]
    assert 'TIDEGLASS surface active' in log and changed(bare, image, left) > 2000, log[-2400:]
    image, log = frame(liquids, 0, 1, absent, magma_receiver_view=1)
    unloaded = 'TIDEGLASS surface skipped: liquid heights are still loading or unavailable for this map'
    unlisted = 'TIDEGLASS surface skipped: no liquid archive entry separates magma from slime here'
    assert unloaded in log and unlisted not in log, log[-2400:]
    assert 'TIDEGLASS magma receiver active' not in log and image == bare

    write_liquids(archive, ((WATER, -1),))
    image, log = frame(liquids, 0, 1, magma_receiver_view=1)
    assert unlisted in log and unloaded not in log, log[-2400:]
    assert 'TIDEGLASS magma receiver active' not in log and image == bare

    write_liquids(archive, POOLS)
    stock, _ = frame(pools, 0)
    surfaced, log = frame(pools)
    assert 'TIDEGLASS surface active material=water' in log, log[-2400:]
    assert changed(stock, surfaced, left) > 2000, 'the water pool lost its surface'
    wrong = changed(stock, surfaced, half)
    assert not wrong, f'{wrong} slime pixels were painted as water'
    assert all(a[3] == b[3] for x, y in zip(stock, surfaced) for a, b in zip(x, y))
    print('Tideglass surface: water is painted and the slime pool beside it keeps its native pixels')

    # The fog must reach the slime with and without a Tideglass surface in the frame.
    fogged_stock, _ = frame(pools, 0, worldfog=1)
    fogged, log = frame(pools, worldfog=1)
    assert 'WORLDFOG active' in log, log[-1500:]
    assert changed(stock, fogged_stock, far) > 1000
    assert not changed(fogged_stock, fogged, half), 'the slime pool lost its fog beside a Tideglass surface'

    # Real settings, loading the archive in the background over several frames.
    def real(surface, family, closed='Tideglass', effects=1):
        (root / 'water.ini').write_text(SURFACE_INI.replace('Surface = 1', f'Surface = {surface}'), encoding='ascii')
        return run(3, directory=layer, water_scene=pools, haze_scene='tideglass-surface', ao_strength=0, haze=0, depth_max=1,
                   extra_frames=12, quality={'Effects': effects}, test_env={'NORTHLIGHT_VKLAYER_EVIDENCE': family, 'NORTHLIGHT_TEST_CLOSED_FAMILIES': closed,
                                                            'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '10'})

    off, off_log = real(0, 'Tideglass')
    on, log = real(1, 'Tideglass')
    closed, closed_log = real(1, 'Settings')
    assert 'TIDEGLASS surface active' in log and 'TIDEGLASS liquid medium active map=' in log, log[-2400:]
    assert changed(off, on, left) > 2000 and not changed(off, on, half), 'saved settings painted the wrong pool'
    assert 'TIDEGLASS surface active' not in off_log + closed_log and closed == off
    released, log = real(1, 'AoBloom', closed='')
    assert re.search(r'GATE evidence=AoBloom accepted=.*Tideglass', log) and 'TIDEGLASS surface active' in log, log[-2400:]
    assert released == on, 'the accepted family paints other water than its evidence'
    _, log = real(1, 'AoBloom', closed='', effects=0)
    assert not re.search(r'TIDEGLASS .* active', log), log[-2400:]
    (root / 'water.ini').write_text(SURFACE_INI, encoding='ascii')
    print('Tideglass surface: water.ini and the family switch select the same water pixels as the forced pass')

    write_liquids(archive, ALL_LIQUIDS)
    for scene in (liquids, liquids + '-subpixel'):
        image, log = view(scene, 0)
        assert re.search(r'TIDEGLASS liquid medium active map=\w+ slime=1 magma=1', log), log[-2400:]
        for name, box, colour in (('water', left, water_seen), ('far slime', far, slime_seen),
                                  ('front slime', slime_front, slime_seen), ('magma', magma_front, magma_seen)):
            assert share(image, box, colour) == 1, (scene, name, share(image, box, colour), image[box[1]][box[0]])
    native, _ = frame(liquids, 0)
    surfaced, _ = frame(liquids)
    assert changed(native, surfaced, left) > 2000 and not changed(native, surfaced, half)
    receiver, log = frame(liquids, 0, 1, magma_receiver_view=1)
    assert 'TIDEGLASS magma receiver active' in log, log[-2400:]
    x0, y0, x1, y1 = magma_front
    assert all(pixel[:2] == (255, 0) for row in receiver[y0:y1] for pixel in row[x0:x1]), receiver[150][270]
    assert not changed(native, receiver, (0, 0, 238, H)), 'slime or water entered the magma receiver'
    for snapshot in ('color', 'depth'):
        before, _ = frame(pools, 0, water_view=snapshot, water_snapshot=1)
        after, _ = frame(liquids, 0, water_view=snapshot, water_snapshot=1)
        assert before == after, f'{snapshot}: a liquid entered the scene behind the liquids'
    print('Tideglass liquids: water, slime and magma keep separate coverage in one frame')

    # Two liquids at the same height, and a pool the archive does not know at that height.
    write_liquids(archive, ALL_LIQUIDS + ((WATER, -3), (WATER, -2)))
    image, _ = view(liquids, 0)
    assert share(image, far, refused) == share(image, magma_front, refused) == 1, (image[120][200], image[150][270])
    assert share(image, left, water_seen) == 1
    surfaced, _ = frame(liquids)
    assert not changed(native, surfaced, half), 'conflicting liquids were painted'
    write_liquids(archive, ((SLIME, -40),))
    image, _ = view(liquids, 0)
    assert share(image, far, water_seen) == share(image, left, water_seen) == share(image, magma_front, refused) == 1

    write_liquids(archive, ALL_LIQUIDS)
    unknown, _ = frame(liquids + '-unknown', 0)
    image, log = frame(liquids + '-unknown')
    assert image == unknown and 'TIDEGLASS surface skipped' in log, log[-2400:]

    # An upright liquid with a shader discard, opaque scenery and a blended overlay in front of it.
    upright = -50, 50, (-8, 90)
    native, _ = frame('surface', 0)
    for kind in (WATER, SLIME):
        write_liquids(archive, ((kind, *upright), (MAGMA, -90)))
        surfaced, log = frame('surface')
        assert (surfaced[165][242] != native[165][242]) == (kind == WATER), (kind, surfaced[165][242])
        for name, x, y in (('sky', 252, 22), ('dry', 56, 156), ('discard', 221, 130), ('opaque', 204, 148)):
            assert surfaced[y][x] == native[y][x], (kind, name)
        assert (surfaced[139][270] != native[139][270]) == (kind == WATER), (kind, 'overlay')
        assert kind == WATER or surfaced == native, 'slime was painted as water'
    print('Tideglass liquids: conflicts, unknown shaders and missing evidence keep the native pixels')

    # Magma glow lights solid surfaces only. The archive knows the lower part of the pool, so the magma above it
    # and the water in front of it have no matching entry.
    scene = 'magma-receiver-mixed'
    write_liquids(archive, ((MAGMA, -50, -.15, (-8, 90)),))
    native, _ = frame(scene, 0)
    glow, log = frame(scene, 0, tideglass_magma_glow=1)
    assert 'TIDEGLASS magma glow active' in log and changed(native, glow), log[-2400:]
    bracketed, log = frame(scene, 0, tideglass_magma_glow=1, tideglass_magma_bracket=1)
    assert 'TIDEGLASS magma native depth bracket captured' in log and 'TIDEGLASS magma glow active' in log, log[-2400:]
    for name, box in (('water', (162, 114, 193, 145)), ('magma', (124, 114, 158, 134))):
        lit = changed(native, bracketed, box)
        assert not lit, f'magma glow painted {lit} visible {name} pixels the archive does not know'
    assert bracketed == glow, f'{changed(glow, bracketed)} pixels depend on the depth bracket'
    print('Tideglass liquids: magma glow leaves visible liquids without archive evidence native in both depth modes')


def fxaa(image, x, y):
    """The colour tideglass/shaders/fxaa_ps.hlsl gives this pixel, as (b, g, r)."""
    def at(u, v):
        u, v = min(max(u, 0), W - 1), min(max(v, 0), H - 1)
        x0, y0 = int(u), int(v)
        x1, y1, fx, fy = min(x0 + 1, W - 1), min(y0 + 1, H - 1), u - x0, v - y0
        return [((image[y0][x0][i] * (1 - fx) + image[y0][x1][i] * fx) * (1 - fy) +
                 (image[y1][x0][i] * (1 - fx) + image[y1][x1][i] * fx) * fy) / 255 for i in range(3)]

    def luma(c):
        return .114 * c[0] + .587 * c[1] + .299 * c[2]

    centre = at(x, y)
    nw, ne, sw, se = (luma(at(x + i, y + j)) for i, j in ((-1, -1), (1, -1), (-1, 1), (1, 1)))
    low, high = min(luma(centre), nw, ne, sw, se), max(luma(centre), nw, ne, sw, se)
    if high - low < max(.0312, high * .125):
        return [c * 255 for c in centre]
    dx, dy = sw + se - nw - ne, nw + sw - ne - se
    scale = 1 / (min(abs(dx), abs(dy)) + max((nw + ne + sw + se) / 32, 1 / 128))
    dx, dy = (min(max(d * scale, -8), 8) for d in (dx, dy))
    near, wide = ([sum(c) / 2 for c in zip(*(at(x + dx * t, y + dy * t) for t in ends))] for ends in ((-1 / 6, 1 / 6), (-.5, .5)))
    wide = [(a + b) / 2 for a, b in zip(near, wide)]
    return [c * 255 for c in (wide if low <= luma(wide) <= high else near)]


def check_tideglass_surface_controls(run, fixture_dir, root):
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    lamps = root / 'world-cache/lights/Kalimdor.fgl'
    lamps.parent.mkdir(parents=True, exist_ok=True)
    lamps.unlink(missing_ok=True)

    def frame(scene='reflection-pools', surface=1, options=None, **settings):
        # Edge smoothing spreads a change to nearby water, so only its own check turns it on.
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0) | settings
        (root / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items() if v is not None), encoding='ascii')
        return run(3, directory=layer, water_scene=scene, haze_scene='tideglass-sun', tideglass_surface=surface,
                   ao_strength=0, haze=0, depth_max=1, **(options or {}))

    def changed(a, b):
        return [(x, y) for y in range(H) for x in range(W) if a[y][x] != b[y][x]]

    def in_pools(pixels):
        return all(10 <= x < 310 and 106 <= y < 178 for x, y in pixels)

    # A post stands in front of the left pool. Its colour may show on the post alone, never in the water beside it.
    for blur in (0, 4):
        green, _ = frame('reflection-pools-post', WaveStrength=4, SurfaceBlur=blur)
        red, log = frame('reflection-pools-post-red', WaveStrength=4, SurfaceBlur=blur)
        assert 'TIDEGLASS surface active' in log, log[-2400:]
        post = [(x, y) for x, y in changed(green, red) if 96 <= x < 112]
        leaked = [(x, y) for x, y in changed(green, red) if not 96 <= x < 112]
        assert len(post) > 1000 and not leaked, f'SurfaceBlur {blur}: post colour in {len(leaked)} water pixels {leaked[:8]}'

    # The post gives the water a hard edge. Smoothing may change water, never the post, dry ground or alpha.
    for scene in ('reflection-pools-post', 'reflection-pools'):
        native, _ = frame(scene, surface=0)
        sharp, sharp_log = frame(scene, WaveStrength=4)
        smooth, log = frame(scene, WaveStrength=4, AntiAliasing=1)
        assert 'TIDEGLASS edge smoothing active' in log and 'TIDEGLASS edge smoothing' not in sharp_log, log[-2400:]
        smoothed = changed(sharp, smooth)
        painted = set(changed(native, sharp))
        assert smoothed and painted.issuperset(smoothed), f'{scene}: {len(set(smoothed) - painted)} of {len(smoothed)} pixels were not water'
        assert all(a[3] == b[3] for x, y in zip(sharp, smooth) for a, b in zip(x, y)), f'{scene}: smoothing changed alpha'
        # The GPU rounds its filter positions, which can tip a rare pixel to the other sample pair.
        wrong = [(x, y) for x, y in painted if any(abs(a - b) > 2 for a, b in zip(smooth[y][x], fxaa(sharp, x, y)))]
        assert len(wrong) <= 5, f'{scene}: {len(wrong)} of {len(painted)} water pixels differ from the shared FXAA {wrong[:8]}'
        print(f'Tideglass edge smoothing: {scene} changed {len(smoothed)} water pixels and nothing else')
    unset, log = frame('reflection-pools', WaveStrength=4, AntiAliasing=None)
    assert unset == smooth and 'TIDEGLASS edge smoothing active' in log, 'smoothing must be on when the file leaves it out'

    factory, _ = frame()
    for key, low, high in (('WaveStrength', 0, 4), ('WaveSpeed', 0, 10), ('WaveCrestShape', 0, 1), ('WaveCrestSharpness', 0, 1),
                           ('FoamStrength', 0, 4), ('Clarity', .05, 10), ('SurfaceBlur', 0, 4), ('FineHighlights', 0, 1)):
        ends = [frame(**{key: value})[0] for value in (low, high)]
        assert changed(*ends), f'{key} does nothing'
        assert all(in_pools(changed(factory, end)) for end in ends), f'{key} painted outside the water'
        if key == 'SurfaceBlur':
            # Only the wall just under the surface is near enough to blur differently from the deep water beside it.
            assert all(80 <= x < 147 and y < 119 for x, y in changed(*ends)), 'SurfaceBlur changed uniform deep water'

    # A storm hides the sun, so there is no glitter left for Specular to scale.
    storm = dict(options=dict(rain=1))
    glitter, stormy = changed(factory, frame(Specular=0)[0]), changed(frame(**storm)[0], frame(Specular=0, **storm)[0])
    assert len(glitter) > 200 and not stormy, (len(glitter), len(stormy))

    # Water turns dull under a storm or near fog, and stays vivid when the fog is far away. Specular is off to show the colour itself.
    def dulled(**options):
        vivid, dull = (frame(OvercastWater=amount, Specular=0, options=options)[0] for amount in (0, 1))
        pixels = changed(vivid, dull)
        assert in_pools(pixels), 'OvercastWater painted outside the water'
        saturation = [sum(max(image[y][x][:3]) - min(image[y][x][:3]) for x, y in pixels) for image in (vivid, dull)]
        return len(pixels), saturation
    far = dict(test_env={'NORTHLIGHT_TEST_FOG_END': '1500'})
    assert dulled(**far) == (0, [0, 0]), 'clear weather dulled the water'
    for weather in (dict(rain=1, **far), {}):
        count, (vivid, dull) = dulled(**weather)
        assert count > 5000 and dull < vivid * .8, (weather, count, vivid, dull)

    # WaveCrestShape stretches the swell and steepens the small ripples. The knob takes away the ripple half only.
    flat = dict(test_env={'NORTHLIGHT_TEST_TIDEGLASS_FLAT_RIPPLES': '1'})
    steep, flattened = frame(WaveCrestShape=1)[0], frame(WaveCrestShape=1, options=flat)[0]
    assert len(changed(steep, flattened)) > 500, 'WaveCrestShape left the small ripples alone'
    assert frame(WaveCrestShape=0)[0] == frame(WaveCrestShape=0, options=flat)[0], 'ripples were steepened at 0'

    # Samples snapped to whole texels can only mix the wall and the floor in ninths. Filtered ones land in between.
    blurred, _ = frame(SurfaceBlur=4, RefractionDebug=1)
    wall, floor = 20, 255
    mixes = [(floor - blurred[y][x][0]) * 9 / (floor - wall) for y in range(106, 125) for x in range(75, 147)
             if wall + 3 < blurred[y][x][0] < floor - 3]
    between = sum(abs(mix - round(mix)) > .1 for mix in mixes)
    assert len(mixes) > 200 and between > len(mixes) * .4, f'SurfaceBlur snapped open water: {between} of {len(mixes)} mixes are filtered'

    # Open crests need a stretch of swell that gathers foam, which this moment has in the far pool.
    crests = [frame(AnimationSeconds=3100, FoamStrength=2, OpenWaterFoam=1, OpenWaterCrestFoam=value)[0] for value in (0, 1)]
    foam = changed(*crests)
    assert len(foam) > 200 and in_pools(foam), f'open crest foam changed {len(foam)} pixels'
    assert all(sum(crests[1][y][x][:3]) >= sum(crests[0][y][x][:3]) for x, y in foam), 'open crest foam darkened water'

    # A lamp over the left pool leaves a glint, which belongs to the fine highlights.
    plain = [frame(options=dict(catalogue_lamps=1), FineHighlights=value)[0] for value in (0, 1)]
    lamps.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 1) + struct.pack('<8fQII', 7, 1.5, .5, 1, .3, .1, 1, 9, 1, 3, 0))
    lit = [frame(options=dict(catalogue_lamps=1), FineHighlights=value) for value in (0, 1)]
    assert 'TIDEGLASS lamp glints active' in lit[1][1], lit[1][1][-2400:]
    assert 'TIDEGLASS lamp glints active' not in lit[0][1], lit[0][1][-2400:]
    red = [[b[y][x][2] - a[y][x][2] for y in range(H) for x in range(W)] for a, b in (plain, (lit[0][0], lit[1][0]))]
    glint = [i for i, (without, with_lamp) in enumerate(zip(*red)) if with_lamp - without > 20]
    assert len(glint) > 20 and in_pools((i % W, i // W) for i in glint), f'lamp glint covers {len(glint)} pixels'

    # The layer draws neither of these debug views, so they must not cost the water its glints or smoothing.
    finished, _ = frame(options=dict(catalogue_lamps=1), FineHighlights=1, AntiAliasing=1)
    for key in ('ReflectionView', 'SeabedDebug'):
        ignored, _ = frame(options=dict(catalogue_lamps=1), FineHighlights=1, AntiAliasing=1, **{key: 1})
        assert ignored == finished, f'{key} changed {len(changed(ignored, finished))} pixels without showing anything'
    _, log = frame(options=dict(catalogue_lamps=1, tideglass_reflections=1, tideglass_reflection_view=1), FineHighlights=1, AntiAliasing=1)
    assert 'TIDEGLASS lamp glints active' not in log and 'TIDEGLASS edge smoothing active' not in log, log[-2400:]
    lamps.unlink()

    def underwater(medium, seconds):
        (root / 'water.ini').write_text(f'[Water]\nEnable = 1\nWaveStrength = 4\nAnimationSeconds = {seconds}\n', encoding='ascii')
        return run(3, directory=layer, haze_scene='underwater', quads=True, underwater_medium=medium,
                   tideglass_underwater=1, tideglass_slime=int(medium == 'slime'), ao_strength=0, haze=0)[0]
    for medium in ('water', 'slime'):
        still = underwater(medium, 2.75)
        assert still == underwater(medium, 2.75), f'AnimationSeconds did not hold the {medium} still from below'
        assert still != underwater(medium, 900), f'AnimationSeconds does nothing below {medium}'
    print(f'Tideglass surface controls: every control reaches its water, {len(glint)} lamp glint pixels, no post colour leaked')


def check_tideglass_surface_light(run_parallel, write_world_geometry, fixture_dir, root):
    """What lights the water: the sun in the sky, the sky itself, the scene exposure, and no second sun on the bed."""
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    # A small caster far to the side, so the sun shadows run and nothing here is in shade.
    write_world_geometry([(24, 40, 40), (24, 48, 40), (24, 48, 48), (24, 40, 48)], [(0, 1, 2, 0), (0, 2, 3, 0)],
                         cache_root=root / 'world-cache')

    def case(name, scene='tideglass-surface', env=None, options=None, **settings):
        home = root / name
        home.mkdir(parents=True, exist_ok=True)
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0) | settings
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        return 3, dict(directory=layer, settings_root=home, water_scene='reflection-pools', haze_scene=scene, tideglass_surface=1,
                       ao_strength=0, haze=0, depth_max=1, test_env=env or {}, **(options or {}))

    def sky(color, frames, **options):
        return dict(env={'NORTHLIGHT_TEST_SKY_COLOR': color}, options=dict(extra_frames=frames, **options), ScreenReflections=0, Specular=0)

    def noon(direction, fraction=.5):
        return dict(options=dict(sun_direction=direction, day_fraction=fraction, celestialeffects=1))

    # A bed 20 yards away, close enough for the lighting passes to reach it.
    bed = {'NORTHLIGHT_TEST_FOG_DEPTH_STEP': '.99', 'NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM': '1'}

    def lit(shadows):
        return dict(scene='static-sun', env=bed, options=dict(static_shadows=shadows, catalogue_lamps=1), Specular=0)

    cases = dict(dim=dict(env=bed, WaterSceneExposure=.25), bright=dict(env=bed, WaterSceneExposure=1),
                 ahead=noon('.6,0,.8'), aside=noon('0,.6,.8'), morning=noon('.6,0,.8', .3), red=sky('1,0,0', 6), blue=sky('0,0,1', 6), unlit=lit(0), sunlit=lit(125))
    results = dict(zip(cases, run_parallel([case(name, **options) for name, options in cases.items()])))
    image = {name: result[0] for name, result in results.items()}
    for name, (_, log) in results.items():
        assert 'TIDEGLASS surface active' in log, (name, log[-2400:])

    def changed(a, b):
        return [(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]]

    def median(name, channel):
        values = sorted(image[name][y][x][channel] for y in range(125, 172) for x in [*range(20, 140), *range(190, 300)])
        return values[len(values) // 2]

    exposed = changed('dim', 'bright')
    assert len(exposed) > 5000 and all(10 <= x < 310 and 106 <= y < 178 for x, y in exposed), f'WaterSceneExposure changed {len(exposed)} pixels'

    # The game's own light moves on its own. Only the time of day moves the sun that glitters.
    assert not changed('ahead', 'aside'), f'the game light moved the glitter in {len(changed("ahead", "aside"))} pixels'
    assert len(changed('ahead', 'morning')) > 200, 'the time of day does not move the glitter'

    warm, cold = (median(name, 2) - median(name, 0) for name in ('red', 'blue'))
    assert warm - cold > 6, f'the water reflects the same sky under a red and a blue one: red minus blue {warm} and {cold}'

    assert 'WORLDLIGHTING entry=WorldLightingSoft sun=1' in results['sunlit'][1], results['sunlit'][1][-2400:]
    extra = [median('sunlit', channel) - median('unlit', channel) for channel in range(3)]
    assert max(map(abs, extra)) <= 3, f'the lighting passes add the sun to the bed again: {extra}'
    print(f'Tideglass surface light: {len(exposed)} exposed pixels, sky colour difference {warm - cold}, added bed light {extra}')


def check_tideglass_caustics(run_parallel, write_world_geometry, fixture_dir, root):
    """Sunlight gathered by the waves reaches the bed only where the sun does, above the surface and below it."""
    side = [(24, 40, 40), (24, 48, 40), (24, 48, 48), (24, 40, 48)]          # shades nothing in view
    roof = [(-60, -200, 30), (100, -200, 30), (100, 0, 30), (-60, 0, 30)]   # shades the left half of the view
    clients = {}
    for name, caster in (('open', side), ('roof', roof)):
        stage_layer(fixture_dir, root / name / 'layer')
        write_liquids(root / name / 'northlight-liquids-d3d11.bin', ((WATER, 4),))
        write_world_geometry(caster, [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / name / 'world-cache')
        clients[name] = root / name / 'layer'
    # The bed is a wall 20 yards ahead, so the sun has to stand behind the camera to light it.
    bed = {'NORTHLIGHT_TEST_FOG_DEPTH_STEP': '.99', 'NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM': '1'}

    def case(client='open', *, below=False, shadows=125, sun='-.6,0,.8', env=None, options=None, **settings):
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0, Specular=0, FoamStrength=0, Scatter=0,
                        OvercastWater=0, WaveStrength=0, ScreenReflections=0) | settings
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        view = dict(water_scene='reflection-ceiling', underwater_medium='water', tideglass_underwater=1) if below else \
            dict(water_scene='reflection-pools', tideglass_surface=1)
        return 3, dict(directory=clients[client], settings_root=home, static_shadows=shadows, sun_direction=sun, ao_strength=0, haze=0, depth_max=1,
                       test_env=bed | {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'} | (env or {}), **dict(haze_scene='static-sun') | view | (options or {}))
    case.count = 0

    cases = {}
    for view, below in (('above', False), ('below', True)):
        cases |= {f'{view}_{name}': case(below=below, **options) for name, options in dict(
            lit={}, shaded=dict(client='roof'), off=dict(Caustics=0), shaded_off=dict(client='roof', Caustics=0), strong=dict(Caustics=4),
            unshadowed=dict(shadows=0), unshadowed_off=dict(shadows=0, Caustics=0), other_sun=dict(sun='-.4,.45,.8'),
            other_sun_off=dict(sun='-.4,.45,.8', Caustics=0), storm=dict(options=dict(rain=1)),
            storm_off=dict(options=dict(rain=1), Caustics=0)).items()}
    # In the game the outdoor state is off while the camera is submerged.
    for name in ('open', 'roof'):
        for caustics in (0, 1):
            cases[f'submerged_{name}_{caustics}'] = case(name, below=True, env={'NORTHLIGHT_TEST_CLIENT_RAIN': '0'}, Caustics=caustics)
    # Someone 12 yards ahead, whose shadow falls into the left pool. The detail map and the near map each hold them in turn.
    for name, shadow, detail in (('absent', 0, 0), ('near', 1, 0), ('detail', 1, 1)):
        for caustics in (0, 1):
            cases[f'actor_{name}_{caustics}'] = case(
                sun='-.9,-.3,.32', env={'NORTHLIGHT_TEST_ACTOR_RECT': '-.6,.5,-.42,.75'}, Caustics=caustics,
                options=dict(haze_scene='static-sun-actor', actor_shadows=shadow, actor_detail=detail, actor_in_detail=detail, actor_distance=12))
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}

    def gathered(name):
        return {(x, y): sum(image[f'actor_{name}_1'][y][x][:3]) - sum(image[f'actor_{name}_0'][y][x][:3]) for y in range(H) for x in range(W)}
    alone = gathered('absent')
    for name in ('near', 'detail'):
        shaded = [at for at, light in gathered(name).items() if light < alone[at] - 2]
        assert len(shaded) > 100 and all(115 <= x < 147 and 130 <= y < 165 for x, y in shaded), \
            f'the {name} actor map takes caustics from {len(shaded)} pixels {shaded[:8]}'

    swimming = {name: max(sum(image[f'submerged_{name}_1'][y][x][:3]) - sum(image[f'submerged_{name}_0'][y][x][:3])
                          for y in range(95, 172) for x in range(20, 140)) for name in ('open', 'roof')}
    assert swimming['open'] > 20 and swimming['roof'] <= 3, f'a swimmer sees caustics of {swimming} levels in the sun and under a roof'

    for view, rows in (('above', range(125, 172)), ('below', range(95, 172))):
        active = 'TIDEGLASS surface active' if view == 'above' else 'TIDEGLASS underwater active'
        for name in cases:
            if name.startswith(view):
                assert active in results[name][1], (name, results[name][1][-2400:])

        # The post and the pools' edges stay out of it.
        left, right = ([(x, y) for y in rows for x in columns] for columns in (range(20, 140), range(190, 300)))

        def light(name, without, pixels):
            """How much brighter each pixel is than in the second image."""
            return [sum(image[f'{view}_{name}'][y][x][:3]) - sum(image[f'{view}_{without}'][y][x][:3]) for x, y in pixels]

        shadow = light('lit', 'shaded', left)
        assert max(shadow) > 20, f'{view}: caustics shine in the shade of a roof, which takes at most {max(shadow)} levels from them'
        assert max(map(abs, light('lit', 'shaded', right))) <= 3, f'{view}: the roof changed caustics in the sun'
        full, dark, sunny = light('lit', 'off', left + right), light('shaded', 'shaded_off', left), light('shaded', 'shaded_off', right)
        assert max(full) > 20 and min(full) >= -3, f'{view}: Caustics = 0 changed the light by {min(full)} to {max(full)} levels'
        assert max(map(abs, dark)) <= 3 and max(sunny) > 20, f'{view}: {max(dark)} levels of caustics in the shade, {max(sunny)} beside it'
        strong = sum(light('strong', 'off', left + right)) / sum(full)
        assert 3.4 < strong < 4.2, f'{view}: Caustics = 4 gives {strong:.2f} times the light'
        apart = max(abs(a - b) for a, b in zip(full, light('unshadowed', 'unshadowed_off', left + right)))
        assert apart <= 4, f'{view}: shadow maps with nothing in the way change the caustics by {apart} levels'
        moved = sum(abs(a - b) > 6 for a, b in zip(full, light('other_sun', 'other_sun_off', left + right)))
        assert moved > 500, f'{view}: the sun direction moved the caustics in only {moved} pixels'
        assert max(map(abs, light('storm', 'storm_off', left + right))) <= 3, f'{view}: caustics in a storm'
        print(f'Tideglass caustics {view} the surface: up to {max(full)} levels in the sun, {max(dark)} in the shade, {moved} pixels follow the sun')


def check_tideglass_caustic_bounce(run_parallel, write_world_geometry, fixture_dir, root):
    """Waves throw sunlight back onto the walls beside the water and whatever hangs over it, but only where the sun reaches them."""
    side = [(24, 40, 40), (24, 48, 40), (24, 48, 48), (24, 40, 48)]          # shades nothing in view
    roof = [(-60, -200, 30), (100, -200, 30), (100, 0, 30), (-60, 0, 30)]   # shades the water left of the camera
    bridge = [(-60, -7, 30), (200, -7, 30), (200, 7, 30), (-60, 7, 30)]      # shades 14 yards of water along the view
    everywhere, distant = [(WATER, -3)], [(WATER, -3, -3, (300, 400))]
    banks = [(WATER, -3, -3, (.5, 90), y) for y in ((-90, -9), (9, 90))]    # none below the middle of the bridge
    for name, caster, liquid in (('open', side, everywhere), ('roof', roof, everywhere), ('dry', side, distant), ('unknown', side, None),
                                 ('bridge', bridge, everywhere), ('ashore', bridge, banks)):
        stage_layer(fixture_dir, root / name / 'layer')
        if liquid:
            write_liquids(root / name / 'northlight-liquids-d3d11.bin', liquid)
        write_world_geometry(caster, [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / name / 'world-cache')

    views = dict(wall={'NORTHLIGHT_TEST_GROUND_PLANE': '-1', 'NORTHLIGHT_TEST_GROUND_WALL': '20'},
                 underside={'NORTHLIGHT_TEST_GROUND_PLANE': '2'}, ground={'NORTHLIGHT_TEST_GROUND_PLANE': '-2'})

    def case(view, client='open', *, shadows=125, sun='-.6,0,.8', seconds=2.75, options=None, **settings):
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        settings = dict(Enable=1, Surface=1, AnimationSeconds=seconds, TestRain=0, OvercastWater=0) | settings
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        wait = '300' if client == 'unknown' else '5000'
        return 3, dict(directory=root / client / 'layer', settings_root=home, haze_scene='static-sun', tideglass_surface=1, static_shadows=shadows,
                       sun_direction=sun, ao_strength=0, haze=0, depth_max=1,
                       test_env=views[view] | {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': wait}) | (options or {})
    case.count = 0

    cases = {}
    for view in views:
        for name, options in dict(lit={}, shaded=dict(client='roof'), strong=dict(Caustics=4), later=dict(seconds=4.5), storm=dict(options=dict(rain=1)),
                                  unshadowed=dict(shadows=0), dry=dict(client='dry'), unknown=dict(client='unknown'),
                                  away=dict(sun='.6,0,.8'), away_shaded=dict(client='roof', sun='.6,0,.8'),
                                  aside=dict(sun='0,.6,.8'), noon=dict(sun='-.1,0,.995')).items():
            cases[view, name] = case(view, **options)
            cases[view, name + '_off'] = case(view, **options | dict(Caustics=0))
    for name, options in dict(bridge=dict(client='bridge'), ashore=dict(client='ashore'), bridge_storm=dict(client='bridge', options=dict(rain=1))).items():
        for sun, direction in dict(slant='-.6,0,.8', noon='-.1,0,.995').items():
            cases['underside', f'{name}_{sun}'] = case('underside', sun=direction, **options)
            cases['underside', f'{name}_{sun}_off'] = case('underside', sun=direction, Caustics=0, **options)
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    # Waves scatter the light sideways, so the middle of the view is neither lit nor shaded.
    left, right = range(10, 50), range(270, 310)

    def light(view, name, columns, rows=range(H)):
        """How much brighter each pixel is than without caustics."""
        on, off = results[view, name][0], results[view, name + '_off'][0]
        return [sum(on[y][x][:3]) - sum(off[y][x][:3]) for y in rows for x in columns]

    def across(x, y):
        """How many yards right of the camera a pixel of the ceiling is, in the rows above the horizon."""
        return (2 * (x + .5) / W - 1) * (W / H) * 2 / (1 - 2 * (y + .5) / H)

    # The wall stands 20 yards ahead, so the water three yards below the eye meets it in this row.
    waterline = round((1 + 3 / 20 * 1.96) * H / 2)
    for view in ('wall', 'underside'):
        lit = light(view, 'lit', right)
        assert 'TIDEGLASS caustic bounce active' in results[view, 'lit'][1], results[view, 'lit'][1][-2400:]
        assert max(lit) > 15 and min(lit) >= 0, f'{view}: the water throws {min(lit)} to {max(lit)} levels back'
        assert max(lit) < 150, f'{view}: {max(lit)} levels is not faint'
        clear = range(25, H)   # the ceiling is so close in the rows above that the scatter crosses the view
        # An underside also takes light from the water up to 10 yards beside it.
        apart = [view == 'wall' or y >= H // 2 or abs(across(x, y)) > 12 for y in clear for x in left]
        assert sum(apart) > len(apart) / 2
        assert max(v for v, far in zip(light(view, 'shaded', left, clear), apart) if far) == 0, f'{view}: shaded water throws light back'
        beside = zip(light(view, 'lit', right, clear), light(view, 'shaded', right, clear), apart)
        assert max(abs(a - b) for a, b, far in beside if far) <= 3, f'{view}: the roof changed the light beside it'
        strong = sum(light(view, 'strong', right)) / sum(lit)
        assert 3 < strong < 4.5, f'{view}: Caustics = 4 gives {strong:.2f} times the light'
        assert sum(abs(a - b) > 3 for a, b in zip(lit, light(view, 'later', right))) > 300, f'{view}: the light stands still'
        for name in ('storm', 'unshadowed', 'dry', 'unknown'):
            assert max(map(abs, light(view, name, range(W)))) == 0, f'{view}: light thrown back with {name}'
        print(f'Tideglass caustic bounce on the {view}: up to {max(lit)} levels, {sum(v > 3 for v in lit)} pixels')
    assert max(light('wall', 'lit', range(W), range(waterline + 1, H))) == 0, 'light on the wall below the water'
    # Sunlit water scatters light onto the foot of any wall, up to 4 yards above it.
    top = round((1 - 1 / 20 * 1.96) * H / 2)
    for name in ('away', 'noon', 'aside'):
        foot = light('wall', name, right, range(waterline - 14, waterline - 1))
        assert max(foot) > 15 and sum(v > 3 for v in foot) > len(foot) / 4, f'{name}: up to {max(foot)} levels, {sum(v > 3 for v in foot)} of {len(foot)} pixels at the foot of the wall'
        assert max(foot) < 150, f'{name}: {max(foot)} levels is not faint'
        print(f'Tideglass caustic bounce at the foot of the wall ({name}): up to {max(foot)} levels, {sum(v > 3 for v in foot)} of {len(foot)} pixels')
    assert max(map(abs, light('wall', 'away', range(W), range(top - 1)))) == 0, 'light high on a wall that faces away from the sun'
    assert max(light('wall', 'away_shaded', left)) == 0, 'shaded water lights the foot of a wall'
    assert max(light('wall', 'aside', range(W))) > 3, 'no light on a wall along the path of the sun'
    for name in ('lit', 'away'):
        beside = [*range(120), *range(200, W)]   # the actor in the middle has a lower edge
        assert max(map(abs, light('ground', name, beside))) == 0, f'light on level ground ({name})'

    # The water below the middle of a bridge is shaded, so what reaches its underside comes from the sunlit water beside it.
    def below_bridge(name):
        on, off = results['underside', name][0], results['underside', name + '_off'][0]
        return [sum(on[y][x][:3]) - sum(off[y][x][:3]) for y in range(25, H // 2 - 10) for x in range(W) if abs(across(x, y)) < 4]

    for sun in ('slant', 'noon'):
        lit = below_bridge(f'bridge_{sun}')
        assert max(lit) > 30 and sum(v > 3 for v in lit) > len(lit) / 10, f'{sun}: up to {max(lit)} levels, {sum(v > 3 for v in lit)} of {len(lit)} pixels under the middle of a bridge'
        assert max(lit) < 100, f'{sun}: {max(lit)} levels is not faint'
        for name in ('ashore', 'bridge_storm'):
            assert max(map(abs, below_bridge(f'{name}_{sun}'))) == 0, f'{sun}: light on a ceiling with {name}'
        print(f'Tideglass caustic bounce under the middle of a bridge ({sun}): up to {max(lit)} levels, {sum(v > 3 for v in lit)} of {len(lit)} pixels')


CLOUD_TIMES = (0, 60, 120, 180, 240, 300, 360, 420)


def check_tideglass_caustic_clouds(run_parallel, write_world_geometry, fixture_dir, root):
    """A procedural cloud in front of the sun dims the caustics, and gives them back when it has drifted on."""
    bed = {'NORTHLIGHT_TEST_FOG_DEPTH_STEP': '.99', 'NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM': '1'}
    below = dict(water_scene='reflection-ceiling', underwater_medium='water', tideglass_underwater=1)
    views = dict(above=(bed, dict(water_scene='reflection-pools', tideglass_surface=1)), below=(bed, below),
                 submerged=(bed | {'NORTHLIGHT_TEST_CLIENT_RAIN': '0'}, below),
                 wall=({'NORTHLIGHT_TEST_GROUND_PLANE': '-1', 'NORTHLIGHT_TEST_GROUND_WALL': '20'}, dict(tideglass_surface=1)))
    for view in views:
        stage_layer(fixture_dir, root / view / 'layer')
        write_liquids(root / view / 'northlight-liquids-d3d11.bin', ((WATER, -3 if view == 'wall' else 4),))
        write_world_geometry([(24, 40, 40), (24, 48, 40), (24, 48, 48), (24, 40, 48)], [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / view / 'world-cache')

    def case(view, caustics, coverage, seconds=0, volume=1):
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\nEnable=1\nSurface=1\nAnimationSeconds=2.75\nTestRain=0\nAntiAliasing=0\nSpecular=0\nFoamStrength=0\n'
                                        f'Scatter=0\nOvercastWater=0\nWaveStrength=0\nScreenReflections=0\nCaustics={caustics}\n', encoding='ascii')
        env, options = views[view]
        env = env | {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000', 'NORTHLIGHT_TEST_CLOUD_SECONDS': str(seconds)}
        return 3, dict(directory=root / view / 'layer', settings_root=home, haze_scene='static-sun', static_shadows=125, sun_direction='-.6,0,.8',
                       ao_strength=0, haze=0, depth_max=1, skyclouds=0, celestialeffects=1, skycloudcoverage=coverage, skycloudvolume=volume, skycloud_source='blue',
                       test_env=env, **options)
    case.count = 0

    skies = dict(clear=dict(coverage=0), overcast=dict(coverage=100), flat=dict(coverage=100, volume=0))
    skies |= {f'drift_{seconds}': dict(coverage=32, seconds=seconds) for seconds in CLOUD_TIMES}
    keys = [(view, sky, caustics) for view in views for sky in skies for caustics in (0, 1) if view == 'wall' or not sky.startswith('drift')]
    results = dict(zip(keys, run_parallel([case(view, caustics, **skies[sky]) for view, sky, caustics in keys])))

    def light(view, sky):
        on, off = results[view, sky, 1][0], results[view, sky, 0][0]
        return sum(max(0, sum(on[y][x][:3]) - sum(off[y][x][:3])) for y in range(H) for x in range(W))
    share = {(view, sky): light(view, sky) / max(light(view, 'clear'), 1) for view, sky, caustics in keys if caustics}
    print('Tideglass caustics under clouds:', {f'{view} {sky}': round(value, 2) for (view, sky), value in share.items()})
    for view in views:
        assert light(view, 'clear') > 3000, f'{view}: no caustics under a clear sky'
        for sky in ('overcast', 'flat'):
            assert .02 < share[view, sky] < .5, f'{view}: {share[view, sky]:.2f} of the caustics are left under {sky} clouds'
    drift = [share['wall', f'drift_{seconds}'] for seconds in CLOUD_TIMES]
    assert min(drift) < .5 and max(drift) > .9, f'drifting clouds leave {drift} of the caustics'


def check_tideglass_hidden_water(run_parallel, fixture_dir, root):
    """Water that is drawn but fully covered soon costs no Tideglass passes, and looks the same once it is back in view."""
    frames = 81

    def case(name, hidden, surface=1):
        home = root / name
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text(SURFACE_INI, encoding='ascii')
        return 3, dict(directory=fixture_dir, settings_root=home, water_scene='surface', haze_scene='tideglass-surface',
                       tideglass_surface=surface, tideglass_ripples=surface, ao_strength=0, haze=0, depth_max=1,
                       extra_frames=frames - 1, test_env={'NORTHLIGHT_TEST_WATER_HIDDEN_FRAMES': str(hidden)})

    cases = dict(hidden=case('hidden', frames), stock=case('stock', frames, 0), visible=case('visible', 0),
                 revealed=case('revealed', 60))
    seen = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in seen.items()}
    # The ripples step once in every frame that draws Tideglass.
    steps = {name: result[1].count('TIDEGLASS ripple step liquid=water') for name, result in seen.items()}
    assert steps['visible'] >= frames - 2, steps
    assert 0 < steps['hidden'] < frames // 2, f"Tideglass ran in {steps['hidden']} of {frames} frames without visible water"
    # 21 frames show the water again. The GPU's answer may take a few of them.
    assert steps['hidden'] + 14 <= steps['revealed'] < steps['visible'], steps
    assert image['hidden'] == image['stock'], 'hidden water changed the picture'
    assert image['visible'] != image['hidden'], 'this scene does not show Tideglass'
    # The remembered sky colours need a moment to settle.
    off = max(abs(p - q) for row_a, row_b in zip(image['revealed'], image['visible']) for u, v in zip(row_a, row_b) for p, q in zip(u, v))
    assert off <= 3, f'water that came back into view is {off} levels off'
    print(f'Tideglass hidden water: {steps}')


def check_tideglass_ripples(run, run_parallel, fixture_dir, root):
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    write_liquids(root / 'northlight-liquids-d3d11.bin', POOLS)
    away = (0, 0, 80)   # beyond the range of the contacts

    def swim(count, up=-1, right=-2, start=5):
        return [(right, up, start + .2 * i) for i in range(count)]

    def case(path, ripples=1, scene='reflection-pools', actor='static-sun-actor-mirror', wakes=0, env=None, **settings):
        """The settings of a run whose path is a list of actor roots (right, up, forward); None drops a recording."""
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        copy2(root / 'northlight-liquids-d3d11.bin', home)
        steps = [('!' if i and path[i - 1] is None else '') + ','.join(map(str, at)) for i, at in enumerate(path) if at]
        return 3, dict(directory=layer, settings_root=home, water_scene=scene, haze_scene=actor, tideglass_surface=1,
                       tideglass_ripples=ripples, tideglass_wakes=wakes, ao_strength=0, haze=0, depth_max=1,
                       test_env={'NORTHLIGHT_TEST_ACTOR_ROOT': ','.join(map(str, away)), 'NORTHLIGHT_TEST_ACTOR_PATH': ';'.join(steps),
                                 'NORTHLIGHT_TEST_TIDEGLASS_RIPPLE_MS': '50', **(env or {})})
    case.count = 0

    def changed(a, b):
        return [(x, y) for y in range(H) for x in range(W) if a[y][x] != b[y][x]]

    def steps(log, liquid='water'):
        found = re.findall(rf'TIDEGLASS ripple step liquid={liquid} frame=(\d+) clear=(\d) passes=(\d+) transport=(\d) movers=(\d+)', log)
        return [tuple(map(int, step)) for step in found]

    def slime_case(ripples, path=None):
        frames, options = case(path or swim(12, up=-3, right=2), ripples)
        return frames, options | {'tideglass_slime': 1}

    moving = swim(12)
    # The same recording twice: the first is dropped, so the waves must not have moved on.
    dropped = moving[:6] + [None, moving[6]] + moving[6:]
    left = moving + [away] * 100
    cases = dict(
        off=case(moving, 0), swim=case(moving), weak=case(moving, RippleStrength=0), dropped=case(dropped),
        idle=case([away] * 12), idle_off=case([away] * 12, 0),
        air=case(swim(12, up=1)), air_off=case(swim(12, up=1), 0),
        slime=slime_case(1), slime_off=slime_case(0), slime_still=slime_case(1, [away] * 12),
        soon=case(moving + [away] * 10), soon_off=case(moving + [away] * 10, 0), late=case(left), late_off=case(left, 0),
        rain=case(moving, RippleStrength=0, TestRain=1), rain_off=case(moving, 0, TestRain=1),
        rain_swim=case(moving, TestRain=1), dry_rings=case(moving, TestRain=1, RainRingStrength=0),
        ship=case([away] * 4, scene='reflection', wakes=1), ship_off=case([away] * 4, 0, scene='reflection', wakes=1),
        culled=case(moving, actor='static-sun-actor-indirect-culled'))
    seen = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in seen.items()}
    log = {name: result[1] for name, result in seen.items()}

    assert 'TIDEGLASS ripple step' not in log['off'], log['off'][-2400:]
    assert 'TIDEGLASS contact ripples active liquid=water map=' in log['swim'], log['swim'][-2400:]
    rings = changed(image['swim'], image['off'])
    assert len(rings) > 200 and all(10 <= x < W // 2 and y > H // 2 for x, y in rings), f'a swimmer changed {len(rings)} pixels'
    for still, reference in (('weak', 'off'), ('idle', 'idle_off'), ('air', 'air_off'), ('slime_still', 'slime_off'),
                             ('rain', 'rain_off'), ('ship', 'ship_off')):
        assert image[still] == image[reference], f'{still}: {len(changed(image[still], image[reference]))} pixels changed'
    for name in ('idle', 'air', 'slime'):
        assert steps(log[name]) and not any(step[4] for step in steps(log[name])), name
    assert any(step[4] for step in steps(log['slime'], 'slime')), 'the slime grid missed a contact in slime'
    slime_rings = changed(image['slime'], image['slime_off'])
    assert len(slime_rings) > 50 and all(x > W // 2 and y > H // 2 for x, y in slime_rings), f'a swimmer changed {len(slime_rings)} slime pixels'
    assert not any(step[4] for step in steps(log['swim'], 'slime')), 'water contact reached slime'
    assert any(step[4] for step in steps(log['culled'])), 'a draw culled on the GPU made no contact'

    # Rain rings and ship wakes work without the grid, and the grid works without them.
    assert 'TIDEGLASS rain rings active' in log['rain'] and 'TIDEGLASS ship wakes active' in log['ship']
    assert changed(image['rain'], image['off']) and changed(image['rain_swim'], image['rain'])
    assert 'TIDEGLASS rain rings active' not in log['dry_rings']

    # A stopped disturbance fades away.
    def strength(name):
        a, b = image[name], image[name + '_off']
        return sum(abs(p - q) for row_a, row_b in zip(a, b) for u, v in zip(row_a, row_b) for p, q in zip(u, v))
    assert strength('late') < strength('soon') * .2, (strength('soon'), strength('late'))

    # Every submitted frame steps each liquid once: only the first clears, and the recording that never ran is repeated.
    history = steps(log['swim'])
    assert len({step[0] for step in history}) == len(history), 'a liquid stepped twice in one frame'
    assert [step[1] for step in history] == [1] + [0] * (len(history) - 1), history
    # 50 ms are three steps of a sixtieth, give or take one that rounding moves to the next frame.
    assert abs(sum(step[2] for step in history) - 3 * (len(history) - 1)) <= 1, history
    repeated = [step[0] for step in steps(log['dropped'])]
    assert len(repeated) == len(set(repeated)) + 1, repeated
    assert image['dropped'] == image['swim'], f"a dropped frame changed {len(changed(image['dropped'], image['swim']))} pixels"
    print(f"Tideglass contact ripples: {len(rings)} pixels, decay {strength('soon')} to {strength('late')}, dropped frame repeated")


def write_banks(path, water, slime, cut=False, pools=((WATER, -1), (SLIME, -3))):
    """Terrain liquids around the camera: water at -1 on the left, slime at -3 on the right, or the two in `pools`.

    Each value is where the ground comes out of that liquid, in yards ahead of the camera. None keeps it far below.
    cut: the archive knows nothing beyond the first 25/3 yards.
    """
    unit = 25 / 6
    tiles = {}
    for column in range(508, 516):
        for row in range(508, 514):
            (kind, height), shore = (pools[1], slime) if column < 512 else (pools[0], water)
            top = (512 - row) * 8 * unit
            # Nine corners and then eight middles, for each row of cells away from the top.
            floor = []
            for line in range(9):
                floor += [top - line * unit] * 9 + ([top - (line + .5) * unit] * 8 if line < 8 else [])
            floor = [height - 20 if shore is None else height + min(max((x - shore) * .3, -20), 4) for x in floor]
            tiles.setdefault((column // 16, row // 16), []).append(struct.pack(
                '<8BQI3f146f', column % 16, row % 16, kind, 0, 0, 8, 8, 1, 2 ** 64 - 1, (0 if row > 511 else 0xfff if row == 511 else 0xffff) if cut else 0, top, (512 - column) * 8 * unit, 0, *floor, height))
    packed, directory, at = b'', b'', 20
    for (x, y), cells in tiles.items():
        raw = b''.join(cells)
        data = zlib.compress(raw)
        directory += struct.pack('<BBBQII', 8, x, y, at, len(data), len(raw)) + b'kalimdor'
        packed += data
        at += len(data)
    path.write_bytes(struct.pack('<8sQI', b'NLLIQ12', at, len(tiles)) + packed + directory)


def check_tideglass_ground(run_parallel, write_world_geometry, fixture_dir, root):
    """The heights of the ground give water its shore foam, slime its folds and both the foam around what stands in them."""
    def client(name):
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        return home

    for name, banks in (('shore', (6, 14)), ('nearer', (4.5, 10)), ('deep', (None, None))):
        write_banks(client(name) / 'northlight-liquids-d3d11.bin', *banks)
    # A bank that only the terrain in the world cache knows about.
    edge = 25 / 3
    for name in ('terrain', 'model', 'bare', 'far_below'):
        write_banks(client(name) / 'northlight-liquids-d3d11.bin', edge, None, cut=True)
    beach = [(1, 60, -3.2), (1, -60, -3.2), (31, -60, 5.8), (31, 60, 5.8)]
    for name, category in (('terrain', 0), ('model', 2)):
        write_world_geometry(beach, [(0, 1, 2, 0), (0, 2, 3, 0)], category=category, cache_root=root / name / 'world-cache')
    # Dalaran floats this high above the terrain.
    write_world_geometry([(x, y, -350) for x, y, _ in beach], [(0, 1, 2, 0), (0, 2, 3, 0)], category=0,
                         cache_root=root / 'far_below' / 'world-cache')
    write_liquids(client('ceiling') / 'northlight-liquids-d3d11.bin', ((WATER, 4),))
    write_world_geometry([(1, 60, -1), (1, -60, -1), (31, -60, 9), (31, 60, 9)], [(0, 1, 2, 0), (0, 2, 3, 0)], category=0,
                         cache_root=root / 'ceiling' / 'world-cache')
    client('no_archive')
    write_world_geometry([(-60, 60, -30), (-60, -60, -30), (60, -60, -30), (60, 60, -30)], [(0, 1, 2, 0), (0, 2, 3, 0)], category=0,
                         cache_root=root / 'no_archive' / 'world-cache')

    def case(name, known=1, *, ripples=0, wall=60, scene='reflection-pools', frames=0, env=None, options=None, **settings):
        settings = dict(Enable=1, Surface=1, Slime=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        env = {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000', 'NORTHLIGHT_TEST_REFLECTION_WALL': str(wall)} | (env or {})
        if known:
            env.setdefault('NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT', '5000')
        if frames:   # a grid that moves, with nothing near enough to touch it
            env |= {'NORTHLIGHT_TEST_ACTOR_ROOT': '0,0,80', 'NORTHLIGHT_TEST_ACTOR_PATH': ';'.join(['0,0,80'] * frames),
                    'NORTHLIGHT_TEST_TIDEGLASS_RIPPLE_MS': '50'}
        return 3, dict(directory=root / name / 'layer', settings_root=home, water_scene=scene,
                       haze_scene='static-sun-actor-mirror' if frames else 'tideglass-surface', tideglass_surface=1, tideglass_slime=1,
                       tideglass_ripples=ripples, ao_strength=0, haze=0, depth_max=1, test_env=env) | (options or {})
    case.count = 0

    standing = dict(frames=12, ShoreWaves=0)
    surf = dict(frames=40, WaveStrength=0, FoamStrength=0)
    below = dict(scene='reflection-ceiling', options=dict(underwater_medium='water', tideglass_surface=0, tideglass_slime=0,
                                                          tideglass_underwater=1))
    cases = dict(
        unknown=case('shore', 0), shore=case('shore'), no_folds=case('shore', SlimeShoreWaves=0), deep=case('deep'),
        terrain=case('terrain'), terrain_off=case('terrain', 0), model=case('model'), bare=case('bare'),
        far_below=case('far_below', ripples=1, wall=9, **standing), no_terrain=case('bare', ripples=1, wall=9, **standing),
        nearer=case('nearer'), in_water=case('deep', ripples=1, wall=6.5, **standing), in_water_off=case('deep', wall=6.5, **standing),
        in_slime=case('deep', ripples=1, wall=19, **standing), in_slime_off=case('deep', wall=19, **standing),
        unseen=case('deep', 0, ripples=1, wall=6.5, **standing), unseen_off=case('deep', 0, wall=6.5, **standing),
        waves=case('shore', ripples=1, ShoreWaves=5, **surf), waves_off=case('shore', ripples=1, ShoreWaves=0, **surf),
        ceiling=case('ceiling', **below), ceiling_off=case('ceiling', 0, **below),
        no_archive=case('no_archive'), no_archive_off=case('no_archive', 0),
        no_archive_below=case('no_archive', **below), no_archive_below_off=case('no_archive', 0, **below),
        no_archive_wall=case('no_archive', ripples=1, wall=6.5, frames=2, ShoreWaves=0,
                             env={'NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT': '1000', 'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '0'}))
    seen = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in seen.items()}
    log = {name: result[1] for name, result in seen.items()}

    def changed(a, b):
        return {(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]}

    def ahead(y, height):
        """How far ahead of the camera a row of pixels meets a surface at this height."""
        return -height * 1.96 / ((y + .5) * 2 / H - 1)

    def split(pixels):
        return {p for p in pixels if p[0] < W // 2}, {p for p in pixels if p[0] >= W // 2}

    active = 'TIDEGLASS ground heights active map='
    for name in cases:
        assert (active in log[name]) == (name not in ('unknown', 'terrain_off', 'unseen', 'unseen_off', 'ceiling_off', 'no_archive_off', 'no_archive_below_off')), (name, log[name][-2400:])
    # A row of pixels shows the liquid at one distance, so the first change has to sit where the ground comes out.
    def bank(a, b, height, shore):
        side = split(changed(a, b))[height == -3]
        assert len(side) > 500, f'{a}: {len(side)} pixels at the bank'
        nearest = ahead(min(y for _, y in side), height)
        assert abs(nearest - shore) < shore * .1, f'{a}: the bank starts at {nearest:.1f} yards instead of {shore:.1f}'
        return len(side)
    foam, folds = bank('waves', 'waves_off', -1, 6), bank('shore', 'no_folds', -3, 14)
    bank('nearer', 'unknown', -3, 10)
    assert not split(changed('shore', 'no_folds'))[0] and not split(changed('waves', 'waves_off'))[1]
    assert changed('shore', 'unknown') and not split(changed('deep', 'unknown'))[1], 'deep slime has folds'
    assert 'NORTHLIGHT_TIDEGLASS' not in log['unknown'] and 'terrain=0 liquid=1 slime=1' in log['shore'], log['shore'][-2400:]

    # The terrain fills in where the archive ends. A model at the same place is no ground.
    assert 'terrain=1' in log['terrain'], log['terrain'][-2400:]
    bank('terrain', 'bare', -1, edge)
    assert image['model'] == image['bare'], len(changed('model', 'bare'))
    assert image['far_below'] == image['no_terrain'], len(changed('far_below', 'no_terrain'))

    # The wall stands in one of the pools. Its foam stays within about a yard of it.
    def contact(name, side, height, wall):
        pixels = split(changed(name, name + '_off'))[side]
        near = [(x, y) for x, y in pixels if 72 <= x < 250 and abs(ahead(y, height) - wall) < 1.5]
        assert len(near) > 100, f'{name}: {len(near)} pixels of foam'
        return pixels, near
    pixels, wet = contact('in_water', 0, -1, 6.5)
    assert all(abs(ahead(y, -1) - 6.5) < 1.5 for _, y in pixels), 'foam away from the wall'
    pixels, glow = contact('in_slime', 1, -3, 19)
    assert len(pixels) == len(glow) and not split(changed('in_slime', 'in_slime_off'))[0], 'glow away from the wall'
    assert image['unseen'] == image['unseen_off'], 'contacts were marked without the heights'
    assert re.search('ripple step liquid=water .* foam=1', log['in_water']) and 'foam=1' not in log['unseen']
    assert len(changed('ceiling', 'ceiling_off')) > 1000, 'the underside ignores the ground'
    for name, effect in (('no_archive', 'surface'), ('no_archive_below', 'underwater')):
        assert 'terrain=1 liquid=0' in log[name] and f'TIDEGLASS {effect} active' in log[name], log[name][-2400:]
        assert image[name] == image[name + '_off'], f'{name}: {len(changed(name, name + "_off"))} pixels of shore on open water'
    assert 'ripple step liquid=water' in log['no_archive_wall'] and 'foam=1' not in log['no_archive_wall'], 'contact passes with no liquid height'
    print(f'Tideglass ground heights: {foam} shore pixels, {folds} slime bank pixels, {len(wet)} and {len(glow)} beside a wall')


def check_tideglass_wetness(run_parallel, fixture_dir, root):
    """The ground gets wet and dries once a frame, with no liquid on screen."""
    def case(count=0, maps='', rain=None, **settings):
        settings = dict(Enable=1, TestRain=1, PuddleFillSeconds=4, PuddleDrySeconds=8) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        env = {'NORTHLIGHT_TEST_GROUND_WETNESS_MS': '1000'} | ({'NORTHLIGHT_TEST_CAMERA_MAPS': maps} if maps else {})
        env |= {'NORTHLIGHT_TEST_RAIN': str(rain)} if rain is not None else {}
        return 3, dict(directory=fixture_dir, settings_root=home, haze_scene='tideglass-surface', tideglass_wetness=1, extra_frames=count,
                       ao_strength=0, haze=0, depth_max=1, test_env=env)
    case.count = 0
    cases = dict(rain=case(6), light=case(6, TestRain=.5), dry=case(6, TestRain=0), off=case(6, Puddles=0),
                 tracked=case(6, rain=1, TestRain=-1), moved=case(maps='Kalimdor,Kalimdor,Kalimdor,Azeroth,Azeroth'))
    log = {name: result[1] for name, result in zip(cases, run_parallel(list(cases.values())))}

    def values(name):
        found = re.findall(r'TIDEGLASS ground wetness frame=(\d+) value=([\d.]+)', log[name])
        frames = [int(frame) for frame, _ in found]
        assert frames == list(range(frames[0], frames[0] + len(frames))), (name, frames)
        assert 'TIDEGLASS surface active' not in log[name]
        return [float(value) for _, value in found]
    assert values('rain') == values('off') == [0, .25, .5, .75, 1, 1, 1], values('rain')
    assert values('light') == [i * .125 for i in range(7)] and not any(values('dry')), values('light')
    tracked = values('tracked')
    assert tracked == sorted(tracked) and tracked[-1] > 0, tracked
    assert values('moved') == [0, .25, .5, 0, .25], values('moved')
    print('Tideglass ground wetness: steady rain, light rain, a new map and no liquid on screen')


def check_tideglass_puddles(run_parallel, write_world_geometry, fixture_dir, root):
    """Puddles gather on the open terrain while it rains and leave everything else alone."""
    height = -2
    ground = [(-90, 90, height), (-90, -90, height), (90, -90, height), (90, 90, height)]
    for name, category in (('terrain', 0), ('forever', 0), ('model', 2), ('bare', None)):
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        if category is not None:
            write_world_geometry(ground, [(0, 1, 2, 0), (0, 2, 3, 0)], category=category, cache_root=home / 'world-cache')
            write_liquids(home / 'northlight-liquids-d3d11.bin', ((WATER, -30, -30, (80, 90)),))

    _write_forever_atmosphere(root / 'forever' / 'forever-atmosphere.bin', sun_rgb=(1, .9, .7), sky_rgb=(.1, .8, .2))

    def case(frames=6, *, client='terrain', puddles=1, scene='tideglass-surface', quads=True, env=None, options=None, **settings):
        settings = dict(Enable=1, AnimationSeconds=2.75, TestRain=1, PuddleFillSeconds=4, PuddleDrySeconds=8) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        env = {'NORTHLIGHT_TEST_GROUND_PLANE': str(height), 'NORTHLIGHT_TEST_GROUND_WETNESS_MS': '1000',
               'NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT': '300' if client == 'bare' else '5000'} | (env or {})
        return 3, dict(directory=root / client / 'layer', settings_root=home, haze_scene=scene, quads=quads, tideglass_wetness=1,
                       tideglass_puddles=puddles, extra_frames=frames, ao_strength=0, haze=0, depth_max=1, test_env=env) | (options or {})
    case.count = 0
    below = dict(options=dict(underwater_medium='water'))
    forever = dict(client='forever', WaterAtmosphere=2, options=dict(celestialeffects=1, celestialstyle=1, day_fraction='0.5'))
    moved = {'NORTHLIGHT_TEST_CAMERA_MAPS': ','.join(['Kalimdor'] * 6 + ['Azeroth'])}
    faded = dict(env={'NORTHLIGHT_TEST_EFFECT_ALPHA': '0.25'})

    def sun(ahead, **weather):
        # The rain has stopped, so the full puddles lie still and mirror the sun in one spot.
        return case(scene='tideglass-sun', quads=False, PuddleDrySeconds=1000, env={'NORTHLIGHT_TEST_GROUND_RAIN_FRAMES': '5'},
                    options=dict(sun_direction=f'{ahead},.612,.26') | weather)
    cases = dict(
        stock=case(puddles=0), dry=case(TestRain=0), off=case(Puddles=0), filling=case(3), full=case(), faint=case(Puddles=.3),
        drying=case(env={'NORTHLIGHT_TEST_GROUND_RAIN_FRAMES': '5'}), dried=case(16, env={'NORTHLIGHT_TEST_GROUND_RAIN_FRAMES': '5'}),
        impacts=case(env={'NORTHLIGHT_TEST_TIDEGLASS_IMPACTS': '1'}),
        open_stock=case(puddles=0, quads=False), open=case(quads=False),
        faded_stock=case(puddles=0, **faded), faded=case(**faded),
        sunny=sun(.747), sun_behind=sun(-.747), storm=sun(.747, rain=1),
        indoors_stock=case(puddles=0, scene='indoors'), indoors=case(scene='indoors'),
        below_stock=case(puddles=0, **below), below=case(**below),
        forever_stock=case(puddles=0, **forever), forever=case(**forever),
        moved=case(0, env=moved), model=case(client='model'), bare=case(client='bare'),
        refused=case(env={'NORTHLIGHT_TEST_REFUSE_TARGET': 'scene'}))
    seen = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in seen.items()}
    log = {name: result[1] for name, result in seen.items()}

    def changed(name, other='stock', by=0):
        return {(x, y) for y in range(H) for x in range(W)
                if max(abs(a - b) for a, b in zip(image[name][y][x], image[other][y][x])) > by}

    def drawn(name):
        """The wetness of every frame with puddles, which has to be the one that the tracker gives everybody else."""
        tracked = dict(re.findall(r'TIDEGLASS ground wetness frame=(\d+) value=([\d.]+)', log[name]))
        puddles = re.findall(r'TIDEGLASS puddles frame=(\d+) value=([\d.]+)', log[name])
        assert all(tracked[frame] == value for frame, value in puddles), (name, tracked, puddles)
        return [float(value) for _, value in puddles]

    assert drawn('full') == [.25, .5, .75, 1, 1, 1], (drawn('full'), log['full'][-2400:])
    assert drawn('filling') == [.25, .5, .75] and drawn('drying')[-1] < 1 and drawn('dried')[-1] < drawn('drying')[-1]
    for name in ('dry', 'off', 'model', 'bare', 'refused', 'moved'):
        assert image[name] == image['stock'], f'{name}: {len(changed(name))} pixels'
    for name in ('indoors', 'below'):
        assert image[name] == image[name + '_stock'] and not drawn(name), f'{name}: {len(changed(name, name + "_stock"))} pixels'
    assert 'puddles skipped: render targets unavailable' in log['refused'] and not drawn('refused')
    assert log['refused'].count('TIDEGLASS puddles skipped') == 1, log['refused'][-2400:]
    assert 'puddles skipped: ground heights' in log['bare'] and not drawn('bare'), log['bare'][-2400:]

    # The spell, the liquid and the actor lie on the ground, or close enough that only their masks keep them dry.
    def area(left, right, top, bottom):
        return {(x, y) for x in range(W) for y in range(H) if left <= (x + .5) * 2 / W - 1 < right and top <= (y + .5) * 2 / H - 1 < bottom}
    spell, liquid, actor = area(-.95, -.65, .3, .9), area(.65, .95, .3, .9), area(-.15, .15, .3, .9)
    wet = changed('full')
    assert 'TIDEGLASS native rain impacts drawn count=' in log['impacts'], log['impacts'][-2400:]
    assert changed('impacts', 'full') & wet, 'rain packet positions have no effect on puddles'
    assert len(wet) > 4000 and all(y >= H // 2 for _, y in wet), len(wet)
    for name, pixels in (('spell', spell), ('liquid', liquid), ('actor', actor)):
        assert not wet & pixels, f'{name}: {len(wet & pixels)} wet pixels'
    clear = changed('open', 'open_stock')
    assert clear & spell and clear & liquid and not clear & actor, 'no puddles without a liquid on screen'

    # Rain streaks and faint spells are see-through, so the puddle behind them has to stay.
    def strength(name):
        return sum(abs(a - b) for x, y in spell & clear for a, b in zip(image[name][y][x], image[name + '_stock'][y][x]))
    through = strength('faded') / strength('open')
    assert .55 < through < .85, f'{through:.3f} of the puddles left behind an effect of 25% opacity'

    glint = changed('sunny', 'sun_behind', by=8)
    assert len(glint) > 200 and image['storm'] == image['sun_behind'], (len(glint), len(changed('storm', 'sun_behind')))
    for name in cases:
        base = name + '_stock' if name + '_stock' in cases else 'open_stock' if name in ('sunny', 'sun_behind', 'storm') else 'stock'
        if not name.endswith('stock'):
            assert all(a[3] == b[3] for ours, stock in zip(image[name], image[base]) for a, b in zip(ours, stock)), f'{name}: alpha'

    size = {name: len(changed(name, by=8)) for name in ('filling', 'drying', 'dried', 'full', 'faint')}
    assert 0 < size['filling'] < size['full'] and size['dried'] < size['drying'] < size['full'] and 200 < size['faint'] < size['full'], size

    # The far puddles mirror the sky: the client's fog colour, or the sky that is drawn instead of the client's.
    def mirrored(name):
        pixels = [image[name][y][x] for x, y in changed(name, name + '_stock' if name + '_stock' in cases else 'stock', by=8) if y < H * .6]
        return [sum(p[i] for p in pixels) / len(pixels) for i in range(3)]
    fog, green = mirrored('full'), mirrored('forever')
    assert 'puddles active map=Kalimdor sky=fog' in log['full'] and 'puddles active map=Kalimdor sky=palette' in log['forever'], log['forever'][-2400:]
    assert green[1] > green[0] + 40 and green[1] > fog[1] + 40 and fog[0] > fog[1], (fog, green)
    print(f'Tideglass puddles: {len(wet)} wet pixels, {size} in puddles; no liquid, actor or spell pixel among them')


def check_tideglass_slime(run_parallel, write_world_geometry, fixture_dir, root):
    """Slime takes the style of its area, on its own pixels and by its own switch."""
    clients = {}

    def layer(cells):
        """A client directory with these liquids. The archive and the world cache sit beside the layer."""
        if cells not in clients:
            home = clients[cells] = root / f'client-{len(clients)}'
            stage_layer(fixture_dir, home / 'layer')
            if cells:
                write_liquids(home / 'northlight-liquids-d3d11.bin', cells)
            wall = 38
            write_world_geometry([(wall, -30, -.8), (wall, 30, -.8), (wall, 30, 30), (wall, -30, 30)],
                                 [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=home / 'world-cache')
        return clients[cells] / 'layer'

    pools, liquids = 'reflection-pools', 'reflection-pools-liquids'
    upright = -50, 50, (-8, 90)
    areas = {'10': .6, '20': .3}

    def case(area='', *, slime=1, scene=pools, cells=POOLS, regions=areas, frames=0, env=None, options=None, **settings):
        settings = dict(Enable=1, Surface=1, Slime=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0, WaveStrength=0) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()) + '[RegionalSlime]\n' +
                                        ''.join(f'{k} = {v}\n' for k, v in regions.items()), encoding='ascii')
        env = {'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000' if cells else '300', 'NORTHLIGHT_TEST_SLIME_AREA': area} | (env or {})
        return 3, dict(directory=layer(cells), settings_root=home, water_scene=scene, haze_scene='tideglass-surface', tideglass_slime=slime,
                       ao_strength=0, haze=0, depth_max=1, extra_frames=frames, test_env=env) | (options or {})
    case.count = 0

    default = {'Default': .4}
    walk = {'NORTHLIGHT_TEST_SLIME_AREA_MS': '500'}
    every = dict(options=dict(tideglass_surface=1, tideglass_magma=1))
    beside = dict(options=dict(tideglass_surface=1, tideglass_magma=1), slime=0)
    # Fine waves only show close to the camera, so the magma pool's height holds slime here.
    sunny = dict(options=dict(haze_scene='tideglass-sun'), scene=liquids, cells=POOLS + ((SLIME, -2), (SLIME, -2.5)), WaveStrength=1)
    rain = {'NORTHLIGHT_TEST_RAIN': '1'}
    flat = dict(ReflectionSurfaceFlat=1, ReflectionProducer=3, ReflectionScenery=1)
    mirror = dict(tideglass_slime_reflections=1, tideglass_slime_mirror=1, actor_occlusion=False)
    cases = dict(
        stock=case(slime=0), missing=case('0,0'), elsewhere=case('11,0'), explicit=case('10,20'), same_child=case('20,0'),
        parent=case('10,21'), zone=case('10,0'), undercity=case('1497,0', RegionalSlimeStrength=.8), undercity_off=case('1497,0', RegionalSlimeStrength=0),
        default=case('11,0', regions=default), default_same=case('11,0', regions={'11': .4}), default_missing=case('0,0', regions=default),
        walk=case('11,0;11,0;10,0', frames=4, env=walk), walked=case('11,0;11,0;10,0', frames=12, env=walk),
        fine=case('10,0', FineHighlights=1, **sunny), standard=case('10,0', FineHighlights=0, **sunny),
        matte=case('10,0', FineHighlights=1, Specular=0, **sunny), matte_standard=case('10,0', FineHighlights=0, Specular=0, **sunny),
        storm=case('10,0', env=rain, **sunny), matte_storm=case('10,0', env=rain, Specular=0, **sunny),
        all_stock=case('10,0', scene=liquids, cells=ALL_LIQUIDS, slime=0), only=case('10,0', scene=liquids, cells=ALL_LIQUIDS),
        beside=case('10,0', scene=liquids, cells=ALL_LIQUIDS, **beside), every=case('10,0', scene=liquids, cells=ALL_LIQUIDS, **every),
        no_archive_stock=case(scene=liquids, cells=(), slime=0), no_archive=case('10,0', scene=liquids, cells=()),
        no_slime=case('10,0', scene=liquids, cells=((WATER, -1), (MAGMA, -2))),
        sky=case('10,0', **flat), mirror=case('10,0', options=mirror, **flat),
        screen=case('10,0', options=mirror, **flat | {'ReflectionProducer': 0}),
        mirror_off=case('10,0', options=mirror, **flat | {'ReflectionScenery': 0}))
    # The same switch from water.ini, behind the family's evidence.
    for name, family, slime in (('saved', 'Tideglass', 1), ('saved_off', 'Tideglass', 0), ('closed', 'Settings', 1)):
        frames, options = case('10,0', Surface=0, Lava=0, Slime=slime, Underwater=0, env={'NORTHLIGHT_VKLAYER_EVIDENCE': family})
        options.pop('tideglass_slime')
        cases[name] = frames, options
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    log = {name: result[1] for name, result in results.items()}
    active = 'TIDEGLASS slime active'

    def changed(a, b):
        return {(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]}

    def tint(name):
        """Mean colour of the slime pool."""
        pixels = [image[name][y][x][:3] for y in range(122, 132) for x in range(180, 300)]
        return [sum(p[i] for p in pixels) / len(pixels) for i in range(3)]

    def apart(a, b):
        return sum(abs(p - q) for p, q in zip(tint(a), tint(b)))

    painted = changed('stock', 'missing')
    assert active in log['missing'] and len(painted) > 2000, (len(painted), log['missing'][-2400:])
    assert all(x >= W // 2 and y > H // 2 for x, y in painted), 'slime left its pool'
    for name in ('missing', 'explicit', 'every', 'only'):
        base = 'all_stock' if name in ('every', 'only') else 'stock'
        assert all(p[3] == q[3] for a, b in zip(image[name], image[base]) for p, q in zip(a, b)), f'{name}: alpha changed'

    # The child area first, then its zone, then the default. Undercity has a value of its own.
    for name, same in (('elsewhere', 'missing'), ('explicit', 'same_child'), ('parent', 'zone'), ('undercity_off', 'missing'),
                       ('default', 'default_same'), ('default_missing', 'missing'), ('walked', 'zone')):
        assert image[name] == image[same], f'{name}: {len(changed(name, same))} pixels differ from {same}'
    steps = [apart('missing', name) for name in ('explicit', 'default', 'zone', 'undercity')]
    assert steps[0] > 1 and steps == sorted(steps), steps
    assert 'zone=10 area=20 source=fixture strength=0.30' in log['explicit'], log['explicit'][-2400:]
    between = apart('missing', 'walk')
    assert .1 * steps[2] < between < .95 * steps[2], (between, steps)

    glints = changed('fine', 'standard')
    assert glints and all(x >= W // 2 and y > H // 2 for x, y in glints) and image['matte'] == image['matte_standard'], len(glints)
    assert image['storm'] == image['matte_storm'], 'slime glitters in a storm'
    assert 'highlights=fine' in log['fine'] and 'highlights=standard' in log['standard']

    # Every liquid keeps to its own pixels, whichever of the others are on.
    slime, others = changed('all_stock', 'only'), changed('all_stock', 'beside')
    assert len(slime) > 1000 and others and not slime & others, (len(slime), len(others), len(slime & others))
    assert changed('beside', 'every') == slime and changed('only', 'every') == others
    assert 'TIDEGLASS surface active' not in log['only'] and 'TIDEGLASS magma receiver active' not in log['only']
    for name, base in (('no_archive', 'no_archive_stock'), ('no_slime', 'all_stock'), ('saved_off', 'stock'), ('closed', 'stock')):
        assert image[name] == image[base] and active not in log[name], (name, len(changed(name, base)), log[name][-2400:])
    assert active in log['saved'] and changed('stock', 'saved') == painted, len(changed('stock', 'saved') ^ painted)

    seen, world = changed('sky', 'screen'), changed('sky', 'mirror')
    assert seen and seen <= painted and world <= painted and world - seen, (len(seen), len(world), log['mirror'][-2400:])
    assert 'TIDEGLASS slime reflections active mode=screen-space source=world' in log['mirror'], log['mirror'][-2400:]
    assert image['mirror_off'] == image['sky'] and 'TIDEGLASS slime reflections' not in log['mirror_off']

    # Opaque scenery, a shader discard and a blended overlay in front of an upright liquid.
    upright_cells = ((SLIME, *upright), (MAGMA, -90))
    front = dict(stock=case('10,0', scene='surface', cells=upright_cells, slime=0), slime=case('10,0', scene='surface', cells=upright_cells))
    front = dict(zip(front, run_parallel(list(front.values()))))
    assert active in front['slime'][1] and front['slime'][0][165][242] != front['stock'][0][165][242], front['slime'][1][-2400:]
    for name, x, y in (('sky', 252, 22), ('dry', 56, 156), ('discard', 221, 130), ('opaque', 204, 148)):
        assert front['slime'][0][y][x] == front['stock'][0][y][x], name
    assert front['slime'][0][139][270] != front['stock'][0][139][270], 'stock slime shows through the overlay'
    # An actor 12 yards away stands in the slime. The client draws it after the liquid, so stock slime hides all of it below the surface.
    def wade(name, slime, drawn):
        env = {'NORTHLIGHT_TEST_ACTOR_DISTANCE': '12'} | ({'NORTHLIGHT_TEST_ACTOR_RECT': '.4,.3,.6,.6'} if drawn else {})
        return case('10,0', slime=slime, env=env, options=dict(haze_scene='static-sun-actor' + name, tideglass_ripples=0))
    waders = {(name, slime, drawn): wade(name, slime, drawn) for name in ('', '-indirect-culled') for slime in (0, 1) for drawn in (0, 1)}
    waders = dict(zip(waders, run_parallel(list(waders.values()))))
    below = {(x, y) for y in range(H * 3 // 4, H * 3 // 4 + 4) for x in range(W * 7 // 10 + 2, W * 8 // 10 - 2)}
    seen_below = []
    for name in ('', '-indirect-culled'):
        stock, slimed = ({(x, y) for x, y in below if waders[name, slime, 0][0][y][x] != waders[name, slime, 1][0][y][x]} for slime in (0, 1))
        assert not stock, f'{name}: {len(stock)} pixels of the actor show through stock slime'
        assert len(slimed) > len(below) // 2, f'{name}: {len(slimed)} of {len(below)} pixels show the actor in slime ' + waders[name, 1, 1][1][-2400:]
        seen_below.append(len(slimed))
    print(f'Tideglass slime: {len(painted)} pixels, area steps {[round(s, 1) for s in steps]}, {round(between, 1)} on the way, '
          f'{len(glints)} glints, {len(seen)} screen and {len(world)} world reflections, {seen_below} pixels of an actor below the surface')


def fixture_texture_identity():
    """The 64-bit FNV-1a of the fixture's 16x16 BGRA texture, read as RGBA."""
    pixels = bytes((k * 13 + 7) & 255 for k in range(16 * 16 * 4))
    value = 14695981039346656037
    for k in range(len(pixels)):
        value = (value ^ pixels[k if k & 1 else k ^ 2]) * 1099511628211 & 0xffffffffffffffff
    return f'{value:x}'


def check_tideglass_magma(run_parallel, fixture_dir, root):
    """Lava alone switches the shading, halo and glow of ordinary and fel magma."""
    pool, textured, liquids = 'magma-receiver', 'magma-receiver-textured', 'reflection-pools-liquids'
    upright = ((MAGMA, -50, 50, (-8, 90)),)
    fel = {'NORTHLIGHT_TEST_FEL_TEXTURE': fixture_texture_identity()}

    def case(lava, *, scene=pool, cells=upright, family='Tideglass', slime=0, env=None, **options):
        home = root / f'case-{case.count}'
        case.count += 1
        stage_layer(fixture_dir, home / 'layer')
        if callable(cells):
            cells(home / 'northlight-liquids-d3d11.bin')
        else:
            write_liquids(home / 'northlight-liquids-d3d11.bin', cells)
        (home / 'water.ini').write_text(f'[Water]\nEnable = 1\nSurface = 0\nSlime = {slime}\nLava = {lava}\nUnderwater = 0\n'
                                        'AnimationSeconds = 2.75\nTestRain = 0\nAntiAliasing = 0\n', encoding='ascii')
        env = {'NORTHLIGHT_VKLAYER_EVIDENCE': family, 'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'} | (env or {})
        return 3, dict(directory=home / 'layer', settings_root=home, water_scene=scene, haze_scene='tideglass-surface',
                       ao_strength=0, haze=0, depth_max=1, test_env=env) | options
    case.count = 0

    def heat(lava, still=False, flags=4, model="smallfirepit01", quality=None, whitelist=None):
        env = {}
        if still:
            quality = {'HeatShimmerLava' if lava else 'HeatShimmerCampfires': 0}
        if not lava:
            lamps = root / f'case-{case.count}' / 'world-cache/lights/Kalimdor.fgl'
            lamps.parent.mkdir(parents=True, exist_ok=True)
            lamps.write_bytes(struct.pack('<4s3I8fQII', b'FGL1', 2, 48, 1, 4, 0, 1.12, 2, .3, .1, 1, 8, 1, 3, flags))
            config = lamps.parents[2] / 'northlight-heat-shimmer.json'
            if whitelist is None:
                copy2(Path(__file__).resolve().parents[1] / 'client-config' / config.name, config)
            else:
                config.write_text(whitelist, encoding='utf-8')
            if model:
                asset = f'world\\generic\\{model}.m2'.encode()
                lamps.with_suffix('.fgm').write_bytes(
                    struct.pack('<4s5IB', b'FGM1', 1, 1, 1, len(asset), len(model), 5)
                    + asset + model.encode() + struct.pack('<QIQ', 1, 0, 1))
            env['NORTHLIGHT_TEST_HEAT_WAIT'] = '1'
            return case(0, scene=pool + '-heat', family='Lights', catalogue_lamps=1, haze_scene='tideglass-sun', env=env, quality=quality)
        if whitelist is not None:
            home = root / f'case-{case.count}'
            home.mkdir(parents=True, exist_ok=True)
            (home / 'northlight-heat-shimmer.json').write_text(whitelist, encoding='utf-8')
        return case(1, scene=pool + '-heat', env=env, quality=quality)

    mixed = dict(scene=pool + '-mixed')
    bracket = dict(mixed, env={'NORTHLIGHT_VKLAYER_TIDEGLASS_MAGMA_BRACKET': '1'})
    pools = dict(scene=liquids, cells=ALL_LIQUIDS)

    def bank(shore, wall=9.7):
        """Magma at -2 all around the camera, with a wall ahead. The ground comes out of the magma at `shore` yards."""
        return dict(scene=liquids, cells=lambda path: write_banks(path, shore, shore, pools=((MAGMA, -2),) * 2),
                    env={'NORTHLIGHT_TEST_REFLECTION_WALL': str(wall), 'NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT': '5000'})
    cases = dict(
        off=case(0), on=case(1), closed=case(1, family='Settings'),
        still=heat(1, True), shimmer=heat(1), fire=heat(0), cold=heat(0, True), window=heat(0, flags=0),
        bracket_stock=case(0, **mixed), bracket_off=case(0, **bracket),
        bracket_plain=case(1, **mixed), bracket_on=case(1, **bracket),
        unbaked=case(1, env={'NORTHLIGHT_TEST_NO_MAGMA_PATTERNS': '1'}),
        neither=case(0, **pools), lava=case(1, **pools), slime=case(0, slime=1, **pools), both=case(1, slime=1, **pools),
        ordinary_off=case(0, scene=textured), ordinary=case(1, scene=textured), fel=case(1, scene=textured, env=fel),
        fel_whole=case(1, scene=textured + '-whole', env=fel), fel_off=case(0, scene=textured, env=fel),
        bank_off=case(0, **bank(8)), bank=case(1, **bank(8)), no_bank=case(1, **bank(None)),
        distant_bank_off=case(0, **bank(78, 80)), distant_bank=case(1, **bank(78, 80)))
    allowed = ('om_forge_01', 'orcbonfire', 'burningropebridge', 'lavaplug01', 'sc_brazier1', 'ancient_d_braizer')
    excluded = ('generaltorch01', 'orcbrazierlamppost01', 'bu_generator_01', 'unknown', '')
    for model in allowed + excluded:
        cases[model] = heat(0, model=model)
    for model, category in zip(allowed, ('Forges', 'Bonfires', 'BurningScenery', 'Volcanic', 'Braziers', 'Braziers')):
        cases[model + '-off'] = heat(0, model=model, quality={'HeatShimmer' + category: 0})
    # No catalogue or light source. Face Ironforge's Hot Coals from four yards away.
    def coals(map_name, enabled):
        home = root / f'case-{case.count}'
        home.mkdir(parents=True, exist_ok=True)
        config = 'northlight-heat-shimmer.json'
        copy2(Path(__file__).resolve().parents[1] / 'client-config' / config, home / config)
        return case(0, scene=pool + '-heat', family='Lights', catalogue_lamps=0,
                    quality={'HeatShimmerBurningScenery': enabled},
                    env={'NORTHLIGHT_TEST_CAMERA_MAP': map_name, 'NORTHLIGHT_TEST_CAMERA_POSITION': '-4974.59,-1209.67,500.908'})
    cases['coals'] = coals('Azeroth', 1)
    cases['coals-off'] = coals('Azeroth', 0)
    cases['coals-wrong-map'] = coals('Kalimdor', 1)
    cases['lava-limit'] = heat(1, whitelist='{"lava":{"distanceYards":0}}')
    cases['near-limit'] = heat(0, whitelist='{"campfires":{"distanceYards":3,"models":["smallfirepit01"]}}')
    cases['far-limit'] = heat(0, whitelist='{"campfires":{"distanceYards":9,"models":["smallfirepit01"]}}')
    cases['custom'] = heat(0, model='generaltorch01', whitelist='{"forges":["generaltorch01"]}')
    cases['custom-off'] = heat(0, model='generaltorch01', whitelist='{"forges":["generaltorch01"]}',
                               quality={'HeatShimmerForges': 0})
    cases['malformed'] = heat(0, whitelist='{"campfires":["smallfirepit01"],')
    cases['independent'] = heat(0, quality={'HeatShimmerForges': 0, 'HeatShimmerLava': 0})
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    log = {name: result[1] for name, result in results.items()}
    for model in allowed + excluded:
        assert ('HEATSHIMMER' in log[model]) == (model in allowed), model
    assert 'HEATSHIMMER active lava=0 fires=1' in log['coals'], log['coals'][-1500:]
    assert 'HEATSHIMMER' not in log['coals-off'] + log['coals-wrong-map']
    assert image['lava-limit'] == image['still'] and 'HEATSHIMMER' not in log['lava-limit']
    assert 'HEATSHIMMER' not in log['near-limit'] and 'HEATSHIMMER' in log['far-limit']
    assert 'HEATSHIMMER' in log['custom'] and 'HEATSHIMMER' not in log['custom-off']
    assert 'HEATSHIMMER' not in log['malformed']
    assert 'HEATSHIMMER' in log['independent']
    for name in ('still', 'cold', *(model + '-off' for model in allowed)):
        assert 'HEATSHIMMER' not in log[name], name
    passes = 'magma receiver active', 'magma halo prepared', 'magma shade active', 'magma glow active'

    def changed(a, b):
        return {(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]}

    for name in ('on', 'bracket_plain', 'bracket_on', 'lava', 'both', 'ordinary', 'fel', 'fel_whole', 'bank', 'no_bank', 'distant_bank'):
        assert all('TIDEGLASS ' + p in log[name] for p in passes), (name, log[name][-2400:])
    for name, base in (('closed', 'off'), ('bracket_off', 'bracket_stock'), ('unbaked', 'off'), ('fel_off', 'ordinary_off')):
        assert image[name] == image[base], (name, len(changed(name, base)))
    for name in ('off', 'closed', 'bracket_off', 'neither', 'slime', 'ordinary_off', 'fel_off'):
        assert not any('TIDEGLASS ' + p in log[name] for p in passes) and 'native depth bracket captured' not in log[name], (name, log[name][-2400:])
    assert 'native depth bracket captured' in log['bracket_on'] and image['bracket_on'] == image['bracket_plain']
    assert 'magma glow active' not in log['unbaked'], log['unbaked'][-2400:]
    assert 'HEATSHIMMER' in log['on'] and 'HEATSHIMMER' not in log['unbaked']
    assert 'HEATSHIMMER active lava=0 fires=1' in log['fire'], log['fire'][-1800:]
    assert 'HEATSHIMMER' not in log['window']
    for base, hot in (('still', 'shimmer'), ('cold', 'fire'), ('coals-off', 'coals')):
        moved = changed(base, hot)
        assert any(112 <= x < 168 and y < 45 for x, y in moved), (hot, len(moved))
        assert not any(168 <= x < 176 and y < 45 for x, y in moved), hot
        assert all(image[base][y][x][3] == image[hot][y][x][3] for x, y in moved), hot

    magma, slime = changed('neither', 'lava'), changed('neither', 'slime')
    assert len(magma) > 500 and len(slime) > 1000 and not magma & slime, (len(magma), len(slime), len(magma & slime))
    assert changed('slime', 'both') == magma and changed('lava', 'both') == slime
    print(f'Tideglass magma: Lava alone switches {len(magma)} pixels; the bracket, slime and a failed bake leave no partial result')

    # The foot of the wall is the ground beside the magma, which takes the colour of the lava. Higher up the wall only gets brighter.
    foot = [(x, y) for y in range(115, 118) for x in range(180, 230)]
    dimmed = [(x, y) for x, y in foot if min(b - a for a, b in zip(image['bank_off'][y][x][:3], image['bank'][y][x][:3])) <= -2]
    assert len(dimmed) == len(foot), (len(dimmed), len(foot), image['bank_off'][116][200], image['bank'][116][200])
    assert all(b >= a for y in range(30, 60) for x in range(180, 230) for a, b in zip(image['bank_off'][y][x], image['bank'][y][x]))
    assert all(b >= a for x, y in foot for a, b in zip(image['bank_off'][y][x], image['no_bank'][y][x])), 'a wall away from any bank was painted as ground'
    print(f'Tideglass magma bank: {len(foot)} pixels of ground take the colour of the lava beside them')
    # The fine ground map ends about 75 yards from the camera.
    distant = {(x, y) for y in range(91, 93) for x in range(180, 230)}
    lit = distant & changed('distant_bank_off', 'distant_bank')
    assert lit == distant, f'{len(lit)} of {len(distant)} pixels beside a shore 78 yards away are lit'

    # The magma spans x 9 to 194; the part from x 96 binds the texture.
    def pool_pixels(x0, x1):
        return [(x, y) for y in range(H // 4 + 5, H) for x in range(x0, x1) if (x, y) in shaded]
    shaded = {(x, y) for x, y in changed('ordinary_off', 'ordinary') if image['ordinary_off'][y][x][:3] == image['ordinary_off'][161][90][:3]}
    left, right = pool_pixels(12, 94), pool_pixels(98, 192)
    assert len(left) > 1500 and len(right) > 1500, (len(left), len(right))
    assert all(image['fel'][y][x] == image['ordinary'][y][x] for x, y in left), 'fel magma recoloured ordinary magma'
    for x, y in right:
        (b0, g0, r0, a0), (b1, g1, r1, a1) = image['ordinary'][y][x], image['fel'][y][x]
        assert r0 > g0 and g1 > r1 and a0 == a1, (x, y, image['ordinary'][y][x], image['fel'][y][x])

    def green_share(name):
        """How much of the red and green light that the glow adds to scenery is green."""
        red, green = (sum(image[name][y][x][c] - image['ordinary_off'][y][x][c] for x, y in glow) for c in (2, 1))
        return green / (red + green)
    glow = changed('ordinary_off', 'fel') - shaded
    # Both halves are within reach of all this scenery, so the mixed pool's glow is a blend.
    shares = [green_share(name) for name in ('ordinary', 'fel', 'fel_whole')]
    assert shares[0] < .4 and shares[2] > .55 and shares[0] + .05 < shares[1] < shares[2] - .05, shares
    print(f'Tideglass fel magma: {len(right)} pixels and their glow turn green beside {len(left)} ordinary ones, '
          f'green light {[round(s, 2) for s in shares]}')


def check_tideglass_immersion(run_parallel, fixture_dir):
    """Being under water matters to the fog and the names whether or not the underwater effect is on."""
    # The fog on a night ridge is drawn above the surface only.
    ridge = dict(directory=fixture_dir, haze_scene='night-ridge', worldfog=1, celestialeffects=1, celestialstyle=1, ao_strength=0, haze=0)
    named = dict(directory=fixture_dir, haze_scene='underwater', quads=True, name_mask=True, ao_strength=0, haze=0)
    air, below, plain_name, water_name = run_parallel([
        (3, ridge | dict(underwater_medium='dry')), (3, ridge | dict(underwater_medium='water')),
        (3, named | dict(underwater_medium='dry', tideglass_underwater=1)), (3, named | dict(underwater_medium='water', tideglass_underwater=1))])
    assert 'WORLDFOG active' in air[1] and 'WORLDFOG active' in below[1], below[1][-2400:]
    assert air[0] != below[0], 'the fog ignored the water around the camera because Underwater is off'
    name_box = [(x, y) for y in range(H * 2 // 5 + 2, H * 103 // 180) for x in range(98, 118)]
    assert 'NAMEMASK active' in water_name[1] and 'TIDEGLASS underwater active' in water_name[1], water_name[1][-2400:]
    assert all(plain_name[0][y][x] == water_name[0][y][x] for x, y in name_box), 'the water tinted a name'
    print('Tideglass underwater: fog follows the immersion without the effect, and names keep their colour')


def check_tideglass_underwater(run_parallel, write_world_geometry, fixture_dir, root):
    """The view from below a level surface, with a red wall and the sky beyond it."""
    def client(name, scenery):
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        write_liquids(home / 'northlight-liquids-d3d11.bin', ((SLIME, 4),) if name == 'slime' else ((WATER, 4),))
        if scenery:
            # Below the surface only, so nothing but the underside can show it.
            write_world_geometry([(20, -40, -30), (20, 40, -30), (20, 40, 3.5), (20, -40, 3.5)],
                                 [(0, 1, 2, 0), (0, 2, 3, 0)], normal=(-1, 0, 0), cache_root=home / 'world-cache')
        return home / 'layer'
    clients = {'water': client('water', True), 'slime': client('slime', True), 'empty': client('empty', False)}

    def case(medium='water', *, on=1, directory=None, scene='reflection-ceiling', env=None, options=None, **settings):
        settings = dict(Enable=1, AnimationSeconds=2.75, TestRain=0, WaveStrength=0, UnderwaterWindow=1, UnderwaterDaylight=0,
                        ReflectionProducer=3, ReflectionScenery=1) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()) + '[RegionalSlime]\n10 = 1\n',
                                        encoding='ascii')
        env = {'NORTHLIGHT_TEST_REFLECTION_WALL': '60', 'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'} | (env or {})
        # An actor_occlusion value only asks for the extra frames that load the world cache.
        return 3, dict(directory=directory or clients.get(medium, clients['water']), settings_root=home, water_scene=scene,
                       haze_scene='tideglass-surface', underwater_medium=medium, tideglass_underwater=int(on and medium != 'slime'),
                       tideglass_slime=int(on and medium == 'slime'), ao_strength=0, haze=0, depth_max=1, test_env=env) | (options or {})
    case.count = 0

    beyond = dict(UnderwaterDebug=1)
    mirror = dict(options=dict(tideglass_underwater_scenery=1, actor_occlusion=False), UnderwaterScenery=1)
    fog = dict(options=dict(worldfog=1))
    noon = {'NORTHLIGHT_TEST_DAY_FRACTION': '.5'}
    dusk = {'NORTHLIGHT_TEST_DAY_FRACTION': '.8816'}
    red_dusk = dict(TwilightShallowColor='1 0 0')
    storm = {'NORTHLIGHT_TEST_RAIN': '1'}
    stale = {'NORTHLIGHT_TEST_STALE_PROJECTION': '1'}
    bubble = {'NORTHLIGHT_TEST_WATER_OVERLAY': 'alpha'}
    direct = dict(env={'NORTHLIGHT_TEST_WORLD_DIRECT': '1'}, options=dict(reuse_world='submitted'))
    inset = 'reflection-ceiling-inset'

    def path(media):
        return dict(env={'NORTHLIGHT_TEST_MEDIUM_PATH': media})

    def swim(medium, ripples):
        """Something swims away from the camera, just below the surface overhead."""
        steps = ';'.join(f'0,3,{8 + .2 * i:.1f}' for i in range(12))
        return case(medium, env={'NORTHLIGHT_TEST_ACTOR_ROOT': '0,0,80', 'NORTHLIGHT_TEST_ACTOR_PATH': steps, 'NORTHLIGHT_TEST_TIDEGLASS_RIPPLE_MS': '50'},
                    options=dict(haze_scene='static-sun-actor-mirror', tideglass_ripples=ripples))

    def ship(wakes, **settings):
        return case(scene='reflection-ceiling-ship', options=dict(tideglass_wakes=wakes), **settings)

    shared = dict(SharedUnderwaterFoam=1)
    rain = dict(TestRain=1)
    cases = dict(
        rain=case(**rain), rain_off=case(**rain, RainRingStrength=0), rain_foam=case(**shared, **rain), rain_scenery=case(**mirror, **rain),
        rain_slime=case('slime', **rain),
        client_rain=case(env={'NORTHLIGHT_TEST_CLIENT_RAIN': '1'}, TestRain=-1), client_dry=case(env={'NORTHLIGHT_TEST_CLIENT_RAIN': '0'}, TestRain=-1),
        ship=ship(1), ship_off=ship(0), ship_foam=ship(1, **shared), ship_foam_off=ship(0, **shared), foam_off=case(FoamStrength=0, **shared),
        swim_water=swim('water', 1), swim_water_off=swim('water', 0), swim_slime=swim('slime', 1), swim_slime_off=swim('slime', 0),
        stock=case(on=0), dry=case('dry'), water=case(), beyond=case(**beyond), paths=case(UnderwaterDebug=2),
        stock_inset=case(on=0, scene=inset), basic=case(scene=inset, **beyond),
        murky=case(UnderwaterVisibility=8), day=case(env=noon, UnderwaterDaylight=1), no_daylight=case(env=noon),
        noon_red=case(env=noon, **red_dusk), dusk=case(env=dusk), dusk_red=case(env=dusk, **red_dusk),
        vivid=case(OvercastWater=0), vivid_storm=case(env=storm, OvercastWater=0), storm=case(env=storm),
        slime=case('slime'), slime_beyond=case('slime', **beyond), slime_off=case('slime', on=0),
        slime_here=case('slime', env={'NORTHLIGHT_TEST_SLIME_AREA': '10,0'}),
        foam=case(**shared), scenery=case(**mirror), bare=case(directory=clients['empty'], **mirror),
        host=case(**mirror | dict(ReflectionProducer=0)),
        inset_scenery=case(scene=inset, **mirror),
        returned=case(scene=inset, env={'NORTHLIGHT_TEST_CAMERA_MAPS': ','.join(['Kalimdor'] * 6 + ['Azeroth'] + ['Kalimdor'] * 6)},
                      **mirror | dict(options=dict(tideglass_underwater_scenery=1))),
        sky_only=case(**mirror | dict(ScreenReflections=0)), slime_scenery=case('slime', **mirror),
        fogged_stock=case(on=0, **fog), fogged=case(**fog), fogged_beyond=case(**fog, **beyond),
        entered=case(**path('dry;dry;water')), left=case(**path('water;water;dry')), entered_slime=case('slime', **path('dry;dry;slime')),
        surfaced_slime=case('slime', **path('slime;slime;dry')),
        stale=case(env=stale), stale_stock=case(on=0, env=stale),
        bubble=case(env=bubble), stock_bubble=case(on=0, env=bubble),
        direct=case(**direct), stock_direct=case(on=0, **direct))
    # The same choices from water.ini alone, behind the family's evidence.
    for name, medium, family, on in (('saved', 'water', 'Tideglass', dict(Underwater=1)), ('saved_off', 'water', 'Tideglass', dict(Underwater=0)),
                                     ('closed', 'water', 'Settings', dict(Underwater=1)),
                                     ('saved_slime', 'slime', 'Tideglass', dict(Underwater=0, Slime=1))):
        frames, options = case(medium, env={'NORTHLIGHT_VKLAYER_EVIDENCE': family}, Surface=0, Lava=0, **dict(Slime=0) | on)
        options.pop('tideglass_underwater'), options.pop('tideglass_slime')
        cases[name] = frames, options
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    log = {name: result[1] for name, result in results.items()}

    def changed(a, b):
        return {(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]}

    # Rows 2 to 73 and columns 10 to 309 show the liquid. Its lower rows are far away and nearly level.
    through = [(x, y) for y in range(4, 60) for x in range(14, 306)]
    wall = [(x, y) for x, y in through if 86 <= x < 234 and y >= 25]
    sky = [(x, y) for x, y in through if x < 80 or x >= 240]
    seabed = [(x, y) for y in range(95, 115) for x in range(90, 230)]
    red, clear = (20, 43, 247), image['stock'][2][2][:3]

    def shows(name, pixels, colour):
        return all(max(abs(a - b) for a, b in zip(image[name][y][x], colour)) <= 1 for x, y in pixels)

    # In some buildings the client draws the world without secondary command buffers.
    assert image['stock_direct'] == image['stock']
    assert 'view=air' in log['direct'], log['direct'][-2400:]
    assert image['direct'] == image['water'], len(changed('direct', 'water'))

    for liquid in ('water', 'slime'):
        name = f'swim_{liquid}'
        rings = changed(name, f'{name}_off')
        assert f'TIDEGLASS contact ripples active liquid={liquid}' in log[name] and len(rings) > 100, (name, len(rings), log[name][-2400:])
        assert all(y < H // 2 for x, y in rings), f'{name}: the ripples left the surface'
    drawn_pairs = [(name, f'{name}_off') for name in ('ship', 'ship_foam', 'foam')]
    drawn_pairs += ('rain', 'water'), ('rain_foam', 'foam'), ('rain_scenery', 'scenery'), ('client_rain', 'client_dry')
    for name, plain in drawn_pairs:
        drawn = [(x, y) for x, y in changed(name, plain) if y < H // 2]
        # Only the client's rain also dulls the water below the surface.
        assert len(drawn) > 500 and (name == 'client_rain' or len(drawn) == len(changed(name, plain))), (name, len(drawn), log[name][-2400:])

    for name in cases:
        if name.startswith('swim'):
            continue
        base = 'stock_inset' if name in ('basic', 'stock_inset', 'inset_scenery', 'returned') else 'stale_stock' if name.startswith('stale') else 'stock_bubble' if 'bubble' in name else 'stock'
        assert all(a[3] == b[3] for p, q in zip(image[name], image[base]) for a, b in zip(p, q)), f'{name}: alpha changed'
    for name in ('dry', 'saved_off', 'closed', 'slime_off'):
        assert image[name] == image['stock'] and 'TIDEGLASS underwater active' not in log[name], (name, log[name][-2400:])

    # The frame after a crossing is the same as one that never saw the other side.
    for name, steady in (('entered', 'water'), ('left', 'stock'), ('entered_slime', 'slime'), ('surfaced_slime', 'stock')):
        assert 'TIDEGLASS underwater active' in log[name] and not changed(name, steady), (name, len(changed(name, steady)), log[name][-2400:])
    assert not changed('rain_off', 'water'), 'RainRingStrength = 0 must leave no rings'
    assert not changed('rain_slime', 'slime'), 'slime has rings from splashes only'
    assert not changed('stale', 'stale_stock') and 'TIDEGLASS underwater active' not in log['stale'], log['stale'][-2400:]

    # Above the surface there is the wall and the sky as they were before the client drew its liquid.
    assert not shows('stock', wall, red)
    for name in ('beyond', 'slime_beyond'):
        assert 'view=air' in log[name], log[name][-2400:]
        assert shows(name, wall, red) and shows(name, sky, clear), (name, image[name][40][160], image[name][40][40])
    assert 'view=scene' in log['basic'] and 'unconfirmed liquid viewport' in log['basic'], log['basic'][-2400:]
    # The finished frame has the client's teal liquid here, the capture has the red wall.
    assert all(p[2] <= p[0] for p in (image['basic'][y][x] for x, y in wall)), 'an unverified capture reached the basic view'
    assert all(p[2] > p[1] and p[2] > p[0] for p in (image['paths'][y][x] for x, y in wall)), 'the surface was not found overhead'
    assert all(p[0] > p[2] for p in (image['paths'][y][x] for x, y in seabed)), image['paths'][105][160]

    assert len(changed('stock', 'water')) > W * H * .9
    for name, medium in (('saved', 'water'), ('saved_slime', 'slime')):
        assert not changed(name, medium), (name, len(changed(name, medium)), log[name][-2400:])
    assert all(sum(image['murky'][y][x][:3]) != sum(image['water'][y][x][:3]) for x, y in seabed), 'UnderwaterVisibility does nothing'
    assert changed('day', 'no_daylight'), 'UnderwaterDaylight does nothing'
    assert not changed('noon_red', 'no_daylight') and changed('dusk_red', 'dusk'), 'TwilightShallowColor must colour the water at dusk only'

    # A see-through draw over the seabed gets the colour of the water in front of it, like the seabed itself.
    drawn = [(x, y) for x, y in changed('stock', 'stock_bubble') if (x, y) in set(seabed)]
    assert len(drawn) > 200, len(drawn)

    def apart(a, b):
        return sum(abs(p - q) for x, y in drawn for p, q in zip(image[a][y][x][:3], image[b][y][x][:3])) / len(drawn)
    assert apart('bubble', 'stock_bubble') > 30, 'the bubble kept its colour from above the water'
    assert 0 < apart('bubble', 'water') < apart('stock_bubble', 'stock'), 'the water in front does not dim the bubble'

    def vividness(name):
        return sum(max(image[name][y][x][:3]) - min(image[name][y][x][:3]) for x, y in seabed)
    # The fixture's fog ends at 317 yards, so the water is a little dull without rain as well.
    assert vividness('client_rain') < vividness('client_dry'), "the client's rain must dull the water"
    # With OvercastWater = 0 a storm still hides the sun or moon, but takes no more than that light.
    assert all(sum(image['vivid_storm'][y][x][:3]) <= sum(image['vivid'][y][x][:3]) for x, y in changed('vivid', 'vivid_storm'))
    clear_water, stormy, dull, dullest = map(vividness, ('vivid', 'vivid_storm', 'water', 'storm'))
    assert min(clear_water, stormy) > dull > dullest, ('fog and rain must dull the water by OvercastWater', clear_water, stormy, dull, dullest)
    assert all(image['slime'][y][x][1] > max(image['slime'][y][x][0], image['slime'][y][x][2]) for x, y in seabed[::50])
    assert changed('slime', 'slime_here'), 'the area colour does not reach the underside of slime'

    for name, shader in (('water', 'basic'), ('foam', 'foam'), ('scenery', 'scenery'), ('bare', 'basic'), ('host', 'scenery'), ('sky_only', 'basic'),
                         ('slime', 'basic'), ('slime_scenery', 'slime-scenery')):
        assert f'shader={shader} ' in log[name], (name, log[name][-2400:])
    for name, plain in (('scenery', 'host'), ('slime_scenery', 'slime')):
        mirrored = changed(name, plain)
        assert 'mirror=world' in log[name] and len(mirrored) > 500, (name, len(mirrored), log[name][-2400:])
        assert all(y < H // 2 for x, y in mirrored), f'{name}: the mirror left the surface'
    assert 'mirror=none' in log['host'] and not changed('bare', 'water') and not changed('sky_only', 'water')

    # No verified air view here either. A map change must still free the scenery, or none loads again.
    assert 'mirror=world' in log['inset_scenery'], log['inset_scenery'][-2400:]
    loads = log['returned'].count('TIDEGLASS static mirror ready')
    assert loads == 2 and not changed('returned', 'inset_scenery'), (loads, len(changed('returned', 'inset_scenery')), log['returned'][-2400:])

    # What lies above the surface must not collect the fog on both sides of it.
    assert changed('stock', 'fogged_stock') and 'WORLDFOG active' in log['fogged']
    assert shows('fogged_beyond', wall, red), image['fogged_beyond'][40][160]
    print(f'Tideglass underwater: {len(wall)} pixels show the captured air view, {len(changed("scenery", "host"))} mirror the seabed, '
          f'an unverified capture and a missing cache keep the basic view')


def check_tideglass_reflection_sources(run_parallel, write_world_geometry, fixture_dir, root):
    """The pools can reflect the visible wall, a wider cached wall behind it, or the two boxes of the fixed scene."""
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    wall = 38
    write_world_geometry([(wall, -30, -.8), (wall, 30, -.8), (wall, 30, 30), (wall, -30, 30)],
                         [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / 'world-cache')
    empty = root / 'empty'
    stage_layer(fixture_dir, empty / 'layer')

    # One yard above the river, with the first box 20 yards ahead over the left pool and clear of the visible wall.
    river = {'NORTHLIGHT_TEST_CAMERA_MAP': 'Azeroth', 'NORTHLIGHT_TEST_CAMERA_POSITION': '-9439.75,-147.717,58.631',
             'NORTHLIGHT_TEST_SKY_COLOR': '.2,.4,.65'}

    def case(producer, scenery, screen, *, passes=1, directory=layer, env=None, **settings):
        """passes=1 asks for every reflection pass, so only the settings can hold one back."""
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0, WaveStrength=0, ReflectionSurfaceFlat=1,
                        ReflectionProducer=producer, ReflectionScenery=scenery, ScreenReflections=screen) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        # An actor_occlusion value only asks for the extra frames that load the world cache.
        return 3, dict(directory=directory, settings_root=home, water_scene='reflection-pools', haze_scene='tideglass-surface',
                       tideglass_surface=1, tideglass_reflections=passes, static_mirror=passes, tideglass_actor_mirror=passes,
                       actor_occlusion=False, ao_strength=0, haze=0, depth_max=1, test_env=env or {})
    case.count = 0

    cases = dict(
        sky=case(3, 1, 1, passes=0), host=case(0, 0, 1), host_scenery=case(0, 1, 1), world=case(3, 1, 1),
        river_sky=case(1, 1, 1, passes=0, env=river), boxes=case(1, 0, 1, env=river),
        sky_selected=case(2, 1, 1), scenery_off=case(3, 0, 1), host_screen_off=case(0, 1, 0), world_screen_off=case(3, 1, 0),
        no_cache=case(3, 1, 1, directory=empty / 'layer'), boxes_away=case(1, 1, 1), boxes_other_map=case(1, 1, 1, env=river | {'NORTHLIGHT_TEST_CAMERA_MAP': 'Kalimdor'}),
        boxes_screen_off=case(1, 1, 0, env=river))
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    log = {name: result[1] for name, result in results.items()}

    def changed(a, b):
        return {(x, y) for y in range(H) for x in range(W) if image[a][y][x] != image[b][y][x]}

    for name in ('sky_selected', 'scenery_off', 'host_screen_off', 'world_screen_off', 'no_cache', 'boxes_away'):
        assert 'TIDEGLASS surface active' in log[name], log[name][-2400:]
        assert not changed('sky', name), f'{name}: {len(changed("sky", name))} pixels reflect more than the sky'
        assert 'TIDEGLASS reflections active' not in log[name], log[name][-2400:]
    for name in ('boxes_screen_off', 'boxes_other_map'):
        assert not changed('river_sky', name), f'{name}: {len(changed("river_sky", name))} pixels reflect more than the sky'
    for name in ('no_cache', 'boxes_away', 'boxes_other_map'):
        assert 'TIDEGLASS reflections show the sky: ' in log[name], log[name][-2400:]

    # The host view has the visible wall only. The world adds what the screen does not show, at both sides of that wall.
    visible, world = changed('sky', 'host'), changed('sky', 'world')
    assert len(visible) > 200 and 'source=host' in log['host'], (len(visible), log['host'][-2400:])
    assert not changed('host', 'host_scenery'), 'the layer has no host scenery to add'
    assert 'TIDEGLASS static mirror active' not in log['host'] + log['host_scenery']
    assert visible < world and len(world - visible) > 200, (len(visible), len(world))
    assert 'source=world' in log['world'] and 'TIDEGLASS static mirror active source=world-cache' in log['world'], log['world'][-2400:]

    # Whatever else the river pools reflect, the box shows in its own colour, orange where the sky is blue.
    boxes = changed('river_sky', 'boxes')
    orange = {(x, y) for x, y in boxes if image['boxes'][y][x][2] - image['river_sky'][y][x][2] > 8
              and image['boxes'][y][x][2] - image['boxes'][y][x][0] > image['river_sky'][y][x][2] - image['river_sky'][y][x][0]}
    column = {(x, y) for x, y in orange if 30 <= x <= 75 and y >= 120}
    assert 'source=fixture' in log['boxes'], log['boxes'][-2400:]
    assert len(column) > 200, f'{len(column)} of {len(boxes)} changed pixels show the box'
    print(f'Tideglass reflection sources: {len(visible)} host, {len(world)} world and {len(column)} fixture pixels; every sky choice matched the plain sky')


def check_tideglass_reflection_scenery(run_parallel, write_world_geometry, fixture_dir, root):
    """Cached scenery off the screen: how far it reaches, also in fog, and indoor models only on request."""
    def case(name, wall, category=2, geometry=None, fog=5000, **settings):
        """A cached wall this many yards ahead. The visible one stands too far off to reflect. Fog hides all beyond `fog` yards."""
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        write_world_geometry(*(geometry or ([(wall, -wall, -.8), (wall, wall, -.8), (wall, wall, wall), (wall, -wall, wall)],
                                            [(0, 1, 2, 0), (0, 2, 3, 0)])), cache_root=home / 'world-cache', category=category)
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0, WaveStrength=0, ReflectionSurfaceFlat=1,
                        ReflectionProducer=3, ReflectionScenery=1, ReflectionDebug=1) | settings
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        return 3, dict(directory=home / 'layer', settings_root=home, water_scene='reflection-pools', haze_scene='tideglass-surface', ao_strength=0,
                       haze=0, depth_max=1, actor_occlusion=False,
                       test_env={'NORTHLIGHT_VKLAYER_EVIDENCE': 'Tideglass', 'NORTHLIGHT_TEST_REFLECTION_WALL': '900',
                                 'NORTHLIGHT_TEST_FOG_END': str(fog)})

    reaches = {470: (True, True, True), 520: (True, False, True), 700: (False, False, True), 860: (False, False, False)}
    cases = {(wall, reach): case(f'wall-{wall}-{reach}', wall, ReflectionDistance=reach) for wall in reaches for reach in (0, 1, 2)}
    cases |= {('indoor', wall, details): case(f'indoor-{wall}-{details}', wall, category=3, ReflectionSceneryDetails=details)
              for wall in (38, 240) for details in (0, 1)}

    def walls(count):
        # Along the right side of the view, where the tree lists the farthest wall first.
        return ([(x, -10 - .005 * i, z) for i in range(count) for x, z in ((-400, -200), (400, -200), (0, 500))],
                [(3 * i, 3 * i + 1, 3 * i + 2, 0) for i in range(count)])
    cases |= {('walls', count): case(f'walls-{count}', 38, geometry=walls(count)) for count in (1, 12000)}
    cases |= {('fog', wall, debug): case(f'fog-{wall}-{debug}', wall, fog=300, ReflectionDebug=debug)
              for wall in (240, 470, 860) for debug in (0, 1)}
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}

    def hits(name):   # ReflectionDebug=1 shows what a ray met in green
        return sum(image[name][y][x][:3] == (0, 178, 0) for y in range(H // 2, H) for x in range(W))
    for wall, reached in reaches.items():
        found = [hits((wall, reach)) for reach in (0, 1, 2)]
        assert all((count > 200) == near and (count == 0) != near for count, near in zip(found, reached)), (wall, found, results[wall, 2][1][-2400:])
    for wall, details, shown in ((38, 0, False), (38, 1, True), (240, 0, False), (240, 1, False)):
        count = hits(('indoor', wall, details))
        assert (count > 200) == shown and (count == 0) != shown, (wall, details, count, results['indoor', wall, details][1][-2400:])
    # Walls hidden behind the first one must not use up the steps a ray may take.
    found = {count: hits(('walls', count)) for count in (1, 12000)}
    assert found[1] > 200 and image['walls', 1] == image['walls', 12000], (found, results['walls', 12000][1][-2400:])
    # Rays end where the fog hides everything they could still meet, and the picture stays the same.
    found = {wall: hits(('fog', wall, 1)) for wall in (240, 470)}
    assert found[240] > 200 and not found[470], (found, results['fog', 470, 1][1][-2400:])
    assert image['fog', 240, 0] != image['fog', 860, 0] and image['fog', 470, 0] == image['fog', 860, 0]
    log = results[470, 1][1]
    assert 'reach=480 of 480 details=0' in log and 'details=1' in results['indoor', 38, 1][1], log[-2400:]
    print('Tideglass reflection scenery: cached walls reached to 480, 528 and 816 yards; indoor models only nearby and on request; '
          'thousands of hidden walls changed nothing')


def check_tideglass_actor_reflections(run_parallel, write_world_geometry, receiver_archive, fixture_dir, root):
    """A moving actor reflects in waves at every ReflectionResolution, also when that changes while the game runs."""
    def case(wall=38, height=-1, percent=100, scene='reflection-pools', actors=1, switches=None, view=6):
        """A cached wall this many yards ahead and an archive water plane at this height. The actor stands 24 yards away."""
        home = root / f'case-{case.count}'
        case.count += 1
        stage_layer(fixture_dir, home / 'layer')
        write_world_geometry([(wall, -30, -.8), (wall, 30, -.8), (wall, 30, 30), (wall, -30, 30)],
                             [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=home / 'world-cache')
        receiver_archive(height, home)
        # Compare the reflection itself before final edge smoothing blends adjacent pools.
        surface = SURFACE_INI + ('AntiAliasing = 0\n' if view == 0 else '')
        (home / 'water.ini').write_text(surface + f'ReflectionProducer = 3\nReflectionResolution = {percent}\n', encoding='ascii')
        return 3, dict(directory=home / 'layer', settings_root=home, water_scene=scene, haze_scene='static-sun-actor-mirror', ao_strength=0,
                       haze=0, depth_max=1, actor_occlusion=False, tideglass_surface=1, tideglass_reflections=1, static_mirror=1,
                       tideglass_actor_mirror=actors, tideglass_reflection_view=view,
                       test_env={'NORTHLIGHT_TEST_REFLECTION_RESOLUTIONS': switches} if switches else {})
    case.count = 0

    sizes = (100, 75, 50)
    hidden = dict(near_wall=dict(wall=10), screen=dict(scene='reflection-pools-screen'), other_plane=dict(height=-2))
    cases = {(percent, actors): case(percent=percent, actors=actors) for percent in sizes for actors in (0, 1)}
    cases |= {(name, percent, actors): case(percent=percent, actors=actors, **options)
              for name, options in hidden.items() for percent in (100, 50) for actors in (0, 1)}
    cases |= {('boundary', percent, actors): case(height=-1.04, scene='reflection-pools-boundary', percent=percent, actors=actors)
              for percent in (50, 75) for actors in (0, 1)}
    # No wall behind the actor here, so the neighboring pool must keep its normal sky color.
    cases |= {('color', percent, actors): case(height=-1.04, scene='reflection-pools-boundary', percent=percent,
                                             actors=actors, wall=-38, view=0)
              for percent in (50, 75) for actors in (0, 1)}
    cases |= {('switched', percent): case(switches=switches) for percent, switches in ((100, '100,50,100'), (75, '100,50,75'), (50, '75,100,50'))}
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}

    def actor(name, reference):   # ReflectionDebug=6 shows actor hits in magenta
        seen = {(x, y) for y in range(H) for x in range(W) if image[name][y][x] != image[reference][y][x]}
        return {(x, y) for x, y in seen if image[name][y][x][:3] == (255, 0, 255)}, seen

    counts = []
    for percent in sizes:
        found, seen = actor((percent, 1), (percent, 0))
        assert len(found) > 40, f'{percent}%: {len(found)} pixels reflect the actor ' + results[percent, 1][1][-2400:]
        # A nearer wall on screen covers the actor from column 83 on. Waves shift that edge by up to 4 pixels.
        assert found == seen and all(60 < x < 90 and y > H // 2 for x, y in found), (percent, sorted(seen - found)[:12], max(found))
        # The test actor's material cuts window rows 103 to 106 out of it. At 75% they land in these rows.
        counts.append(sum(y not in range(132, 147) for _, y in found))
        assert image['switched', percent] == image[percent, 1], f'{percent}% differs after a live switch'
    assert min(counts) > max(counts) * .7, counts
    for percent in (50, 75):
        found, seen = actor(('boundary', percent, 1), ('boundary', percent, 0))
        assert found and all(x >= 75 for x, y in seen), (percent, 'actor outside verified water', sorted(seen)[:8])
        _, painted = actor(('color', percent, 1), ('color', percent, 0))
        assert painted and all(x >= 75 for x, y in painted), (percent, 'actor color outside verified water', sorted(painted)[:8])
    for name in hidden:
        for percent in (100, 50):
            assert image[name, percent, 1] == image[name, percent, 0], f'{name} at {percent}% shows the actor'
    print(f'Tideglass actor reflections in waves: {counts} compared pixels at {sizes} percent, unchanged by live switches')


def check_tideglass_budget(run_parallel, write_world_geometry, fixture_dir, root):
    """GpuBudgetMs counts every pass of a busy frame, and its higher levels trace fewer reflection rays."""
    def case(name, percent=100, level=0, **options):
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        write_world_geometry([(38, -30, -.8), (38, 30, -.8), (38, 30, 30), (38, -30, 30)],
                             [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=home / 'world-cache')
        (home / 'water.ini').write_text(SURFACE_INI + f'ReflectionProducer = 3\nReflectionResolution = {percent}\n', encoding='ascii')
        options = dict(ao_strength=0, haze=0) | options
        return 3, dict(directory=home / 'layer', settings_root=home, water_scene='reflection-pools', haze_scene='tideglass-surface',
                       depth_max=1, actor_occlusion=False, tideglass_surface=1, tideglass_reflections=1, static_mirror=1,
                       test_env={'NORTHLIGHT_TEST_GPU_BUDGET_LEVEL': str(level)}, **options)

    cases = {(percent, 0): case(f'percent-{percent}', percent) for percent in (100, 75, 50)}
    cases |= {(percent, level): case(f'level-{level}-{percent}', percent, level)
              for percent, level in ((100, 1), (100, 2), (100, 3), (75, 3), (50, 2))}
    cases['busy'] = case('busy', ao_strength=60, haze=50, bloom=1, worldfog=1, fogclouds=1, godrays=1, catalogue_lamps=1,
                         static_shadows=60)
    cases['debug'] = case('debug', tideglass_reflection_view=1)
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    assert image[100, 0] != image[75, 0] != image[50, 0] != image[100, 0], 'ReflectionResolution does not change this scene'
    for (percent, level), traced in {(100, 1): 100, (100, 2): 75, (100, 3): 50, (75, 3): 50, (50, 2): 50}.items():
        assert image[percent, level] == image[traced, 0], f'budget level {level} at {percent}% does not trace at {traced}%'

    def passes(log):
        timed = re.search(r'EFFECTS gpu ms per pass \(device destroyed, .*?\): (.*)', log)[1]
        return {item.rsplit(' ', 1)[0] for item in timed.split(', ')}

    log = results['busy'][1]
    names = passes(log)
    missing = {'Tideglass static mirror', 'atmosphere composite', 'horizon haze', 'bloom composite'} - names
    assert not missing, f'{sorted(missing)} not timed among {len(names)} passes'
    assert 'EFFECTS gpu timing is full' not in log, log[-2400:]
    hit = 'Tideglass reflection hit'
    assert hit not in names and hit in passes(results['debug'][1]), 'only the reflection debug views read what the rays met'
    print(f'Tideglass budget: levels 2 and 3 trace at 75 and 50 percent; all {len(names)} kinds of pass in a busy frame are timed')


def check_tideglass_ship_reflections(run_parallel, write_world_geometry, receiver_archive, fixture_dir, root):
    """A ship reflects where it is now, from a model loaded once, and the nearest of ship, scenery, screen and actor wins."""
    faces = [(0, 1, 2, 0), (0, 2, 3, 0)]

    def case(ships='', wall=None, visible=900, models=(7087,), broken=(), actors=0, frames='', view=1, top=20, **settings):
        """Ships are "display,x,y,z,yaw" from the camera. The cached wall stands this many yards ahead, or out of sight behind.
        View 1 paints what was hit green, view 6 paints actors magenta and view 0 is the finished frame."""
        home = root / f'case-{case.count}'
        case.count += 1
        stage_layer(fixture_dir, home / 'layer')
        at = -40 if wall is None else wall
        write_world_geometry([(at, -30, -4), (at, 30, -4), (at, 30, 30), (at, -30, 30)], faces, cache_root=home / 'world-cache')
        # Facing down, so the light leaves it darker than the wall.
        write_world_geometry([(0, -6, -3), (0, 6, -3), (0, 6, top), (0, -6, top)], faces, normal=(0, 0, -1), cache_root=home / 'ship')
        transports = home / 'world-cache/transports'
        transports.mkdir(parents=True, exist_ok=True)
        for display in models:
            copy2(home / 'ship/models' / ('0' * 64 + '.fgs'), transports / f'{display}.fgs')
        for display in broken:
            (transports / f'{display}.fgs').write_bytes(b'FGS2')
        receiver_archive(-1, home)
        settings = dict(ReflectionProducer=3) | settings
        (home / 'water.ini').write_text(SURFACE_INI + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        env = {'NORTHLIGHT_TEST_REFLECTION_WALL': str(visible), 'NORTHLIGHT_TEST_TIDEGLASS_SHIPS': ships}
        if frames:
            env['NORTHLIGHT_TEST_TIDEGLASS_SHIP_FRAMES'] = frames
        return 3, dict(directory=home / 'layer', settings_root=home, water_scene='reflection-pools', haze_scene='static-sun-actor-mirror',
                       ao_strength=0, haze=0, depth_max=1, actor_occlusion=False, tideglass_surface=1, tideglass_reflections=1, static_mirror=1,
                       tideglass_actor_mirror=actors, tideglass_reflection_view=6 if actors else view, test_env=env)
    case.count = 0

    near, left, turned = '7087,38,0,0,0', '7087,38,12,0,0', '7087,38,0,0,60'
    cases = dict(
        none=case(), ship=case(near), left=case(left), turned=case(turned),
        docked=case(near, frames='|'.join((near, near, near))), sailed=case(near, frames='|'.join((near, '7087,38,6,0,0', left))),
        gone=case(near, frames=near + '|0'),
        sky_frame=case(view=0), ship_frame=case(near, view=0),
        behind_wall=case(near, wall=37.5, view=0), wall_only=case(wall=37.5, view=0), before_wall=case(near, wall=38.5, view=0),
        missing=case('8254,38,0,0,0'), broken=case('8254,38,0,0,0', broken=(8254,)), one_missing=case('8254,20,0,0,0;' + near),
        two=case('8254,38,12,0,0;' + near, models=(7087, 8254)),
        far=case('7087,250,79,0,0', top=100), approaching=case('7087,1500,0,0,0'), away=case('7087,1600,0,0,0'),
        screen_hits=case(visible=10), screen_only=case(visible=10, view=0),
        behind_screen=case(near, visible=10, view=0), before_screen=case('7087,8,0,0,0', visible=10, view=0),
        actor=case(actors=1), actor_before=case(near, actors=1), actor_behind=case('7087,12,0,0,0', actors=1), closer=case('7087,12,0,0,0'),
        scenery_off=case(near, ReflectionScenery=0), nothing=case(ReflectionScenery=0))
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}
    log = {name: result[1] for name, result in results.items()}

    def pixels(name, colour):
        return {(x, y) for y in range(H // 2, H) for x in range(W) if image[name][y][x][:3] == colour}
    green, magenta = (0, 178, 0), (255, 0, 255)
    hits = {name: pixels(name, green) for name in cases}
    print({name: len(found) for name, found in hits.items()}, {name: len(pixels(name, magenta)) for name in ('actor', 'actor_before', 'actor_behind')})

    assert not hits['none'] and len(hits['ship']) > 200, (len(hits['none']), len(hits['ship']), log['ship'][-2400:])
    assert 'TIDEGLASS ship reflections active map=' in log['ship'] and 'TIDEGLASS ship' not in log['none'], log['ship'][-2400:]
    # The pool lies left of the centre. Twelve yards to the side moves it across the picture. Turned, the flat sail looks narrower.
    middle = {name: sum(x for x, _ in hits[name]) / len(hits[name]) for name in ('ship', 'left')}
    assert abs(middle['ship'] - middle['left']) > 20, middle
    assert 0 < len(hits['turned']) < len(hits['ship']) * .8, len(hits['turned'])
    # Recorded again on one device, the ship follows its pose and its model is loaded once.
    for name, same in (('docked', 'ship'), ('sailed', 'left'), ('gone', 'none')):
        assert image[name] == image[same], f'{name} differs from {same}'
        assert log[name].count('TIDEGLASS ship models ready') == 1, log[name][-2400:]

    def changed(name, reference, among):
        return sum(image[name][y][x] != image[reference][y][x] for x, y in among)
    def inner(among):   # without the edges, where the resolve mixes in what is beside them
        return {(x, y) for x, y in among if all((x + dx, y + dy) in among for dx in range(-5, 6) for dy in range(-5, 6))}
    ship, screen = inner(hits['ship']), inner(hits['screen_hits'])
    counts = dict(ship=changed('ship_frame', 'sky_frame', ship), behind_wall=changed('behind_wall', 'wall_only', ship),
                  before_wall=changed('before_wall', 'wall_only', ship), over_wall=changed('before_wall', 'ship_frame', ship),
                  behind_screen=changed('behind_screen', 'screen_only', screen), before_screen=changed('before_screen', 'screen_only', screen))
    print(counts, len(ship), len(screen))
    assert min(len(ship), counts['ship'], counts['before_wall']) > max(200, len(ship) * .9), 'the ship must show, also before a wall'
    assert not counts['behind_wall'] and not counts['over_wall'], 'the nearer of ship and wall must hide the other'
    assert len(screen) > 200 and not counts['behind_screen'], 'a nearer wall on screen must hide the ship'
    assert counts['before_screen'] > 200, 'the ship must hide the wall on screen behind it'

    for name, reason in (('missing', 'no model in world-cache/transports'), ('broken', 'reason=')):
        assert image[name] == image['none'] and log[name].count('TIDEGLASS ship not reflected display=8254') == 1 and reason in log[name], log[name][-2400:]
    assert image['one_missing'] == image['ship'] and 'display=8254' in log['one_missing']
    assert hits['two'] >= hits['ship'] | hits['left']
    # Models load from 1536 yards on, long before the ship can show.
    assert hits['far'] and not hits['approaching'], (len(hits['far']), len(hits['approaching']))
    assert 'TIDEGLASS ship models ready' in log['approaching'] and 'TIDEGLASS ship' not in log['away'], log['away'][-2400:]
    assert image['scenery_off'] == image['nothing'] and 'TIDEGLASS ship' not in log['scenery_off']

    actor = pixels('actor', magenta)
    assert len(actor) > 40 and pixels('actor_before', magenta) == actor, (len(actor), len(pixels('actor_before', magenta)))
    # The water behind the ship may still reflect the actor.
    assert not pixels('actor_behind', magenta) & hits['closer'] and len(actor & hits['closer']) > 40, 'a nearer ship must hide the actor'
    print(f"Tideglass ship reflections: {len(hits['ship'])} pixels follow the pose from one load, nearest hit wins, missing models show the sky")


def check_tideglass_reflected_fog_clouds(run_parallel, fixture_dir, root):
    """Fog clouds over the water show in its mirror too, in front of scenery and where it mirrors only the sky."""
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)

    def case(clouds, reflections, percent=100):
        home = root / f'clouds{clouds}-reflections{reflections}-{percent}'
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text(
            '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nWaveStrength = 0\nTestRain = 0\nSpecular = 0\nScatter = 0\n'
            f'OvercastWater = 0\nAntiAliasing = 0\nReflectionSurfaceFlat = 1\nReflectionProducer = 0\nReflectionResolution = {percent}\n',
            encoding='ascii')
        return 3, dict(directory=layer, settings_root=home, water_scene='reflection', haze_scene='rain-clouds', tideglass_surface=1,
                       tideglass_reflections=reflections, fogclouds=clouds, fogclouddensity=200, rainfog=2, rain_lens=0,
                       ao_strength=0, haze=0, depth_max=1)

    names = [(0, 0), (1, 0), (0, 1), (1, 1), (0, 1, 50), (1, 1, 50)]
    results = dict(zip(names, run_parallel([case(*name) for name in names])))
    image = {name: result[0] for name, result in results.items()}
    marker = 'TIDEGLASS reflected fog clouds active'
    for name, (_, log) in results.items():
        assert 'TIDEGLASS surface active material=water prefix=verified' in log, (name, log[-1800:])
        assert ('FOGCLOUDS active' in log) == bool(name[0]), (name, log[-1800:])

    assert marker not in results[1, 0][1]
    grid = [(x, y) for y in range(H) for x in range(W)]
    for percent in ((), (50,)):
        clear, fogged = image[(0, 1, *percent)], image[(1, 1, *percent)]
        # Without a mirrored object both settings show the same sky, so only a mirrored cloud can tell them apart.
        sky = [(x, y) for x, y in grid if clear[y][x] == image[0, 0][y][x]]
        mirrored = [(x, y) for x, y in sky if fogged[y][x] != image[1, 0][y][x]]
        assert len(mirrored) > 200, (percent, len(sky), len(mirrored))
        assert all(y > H // 3 for _, y in mirrored), percent
        assert all(fogged[y][x][3] == clear[y][x][3] for x, y in grid), percent
        assert marker in results[(1, 1, *percent)][1] and marker not in results[(0, 1, *percent)][1], percent
        print(f'Tideglass reflected fog clouds: {len(mirrored)} sky-reflecting water pixels changed at {percent or 100}')


def check_tideglass_reflection_sampling(run_parallel, write_world_geometry, fixture_dir, root):
    """How far reflections reach, how strongly they show, and which receiver a reduced reflection belongs to."""
    layer = root / 'layer'
    stage_layer(fixture_dir, layer)
    write_world_geometry([(38, -30, -.8), (38, 30, -.8), (38, 30, 30), (38, -30, 30)],
                         [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / 'world-cache')

    def case(scene='reflection-pools', wall=10, **settings):
        """The water.ini settings alone decide what is drawn. The wall stands this many yards ahead."""
        settings = dict(Enable=1, Surface=1, AnimationSeconds=2.75, TestRain=0, AntiAliasing=0, WaveStrength=0, ReflectionSurfaceFlat=1,
                        ReflectionProducer=0) | settings
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in settings.items()), encoding='ascii')
        world = dict(actor_occlusion=False) if settings['ReflectionProducer'] == 3 else {}
        return 3, dict(directory=layer, settings_root=home, water_scene=scene, haze_scene='tideglass-surface', ao_strength=0, haze=0,
                       depth_max=1, test_env={'NORTHLIGHT_VKLAYER_EVIDENCE': 'Tideglass', 'NORTHLIGHT_TEST_REFLECTION_WALL': str(wall)}, **world)
    case.count = 0

    state, distance, coverage = (dict(ReflectionDebug=view) for view in (1, 3, 4))
    seams = ('reflection-pools-seam-reed', 'reflection-pools-seam-reed-subpixel')
    cases = {(wall, reach): case(wall=wall, **state, ReflectionDistance=reach) for wall in (470, 520, 700) for reach in (0, 1, 2)}
    cases |= {('legacy', keys): case(wall=520, **state, **dict(keys)) for keys in (
        (('ShortReflectionDistance', 1),), (('ShortReflectionDistance', 0),),
        (('ShortReflectionDistance', 1), ('ReflectionDistance', 0)))}
    cases |= {('fog', wall): case(wall=wall, **coverage) for wall in (60, 200, 280)}
    cases |= {(scene, name, percent): case(scene, **view, ReflectionResolution=percent)
              for scene in seams for name, view in (('distance', distance), ('coverage', coverage), ('colour', {})) for percent in (50, 75, 100)}
    cases |= {('dry', scene): case(scene, Surface=0) for scene in seams}
    cases |= {('world', percent): case(ReflectionProducer=3, ReflectionScenery=1, ReflectionResolution=percent) for percent in (50, 75, 100)}
    cases |= {('dry', 'world'): case(Surface=0)}
    cases |= {(strength, producer): case(Reflection=strength, ReflectionProducer=producer) for strength in (0, 1) for producer in (0, 2)}
    cases |= {('near', value): case(Reflection=1, NearReflection=value) for value in (0, 1)}
    results = dict(zip(cases, run_parallel(list(cases.values()))))
    image = {name: result[0] for name, result in results.items()}

    def pixels(test):
        return {(x, y) for y in range(H) for x in range(W) if test(x, y)}

    def changed(a, b):
        return pixels(lambda x, y: image[a][y][x] != image[b][y][x])

    # Standard reaches 528 yards, Short 480 and Far 816.
    def hits(name):
        return len(pixels(lambda x, y: y > H // 2 and image[name][y][x][:3] == (0, 178, 0)))
    for wall, reached in ((470, (True, True, True)), (520, (True, False, True)), (700, (False, False, True))):
        found = [hits((wall, reach)) for reach in (0, 1, 2)]
        assert all((count > 100) == near and (count == 0) != near for count, near in zip(found, reached)), (wall, found)
    short, unset, explicit = (image[name] for name in cases if name[0] == 'legacy')
    assert short == image[520, 1] and unset == explicit == image[520, 0], 'ShortReflectionDistance must only count without ReflectionDistance'

    # The fixture's fog starts at 100 yards and ends at 300. Camera to water to wall is as deep as the wall itself.
    for wall, expected in ((60, 1), (200, .5), (280, .1)):
        seen = [image['fog', wall][y][x][0] for x, y in pixels(lambda x, y: 110 <= y < 176 and 90 <= x < 146) if image['fog', wall][y][x][0]
                and len(set(image['fog', wall][y][x][:3])) == 1]
        assert len(seen) > 200 and all(abs(value - 255 * expected) <= 3 for value in seen), (wall, len(seen), sorted(set(seen))[:9])

    # A reduced reflection may only repeat what the same pool reflects close by.
    def stray(full, reduced, dry, seam, colour):
        water = changed(full, dry) | changed(reduced, dry)
        wrong = []
        for x, y in water:
            if colour and any(abs(x - edge) < 5 for edge in (83, 236)):
                continue   # the bed under the water also changes colour here, at the sides of the wall
            near = [image[full][v][u] for v in range(max(y - 2, 0), min(y + 3, H)) for u in range(max(x - 2, 0), min(x + 3, W))
                    if (u, v) in water and (u < seam) == (x < seam)]
            if any(not min(p[i] for p in near) - 2 <= image[reduced][y][x][i] <= max(p[i] for p in near) + 2 for i in range(3)):
                wrong.append((x, y))
        return wrong, len(water)

    for name in ('distance', 'coverage', 'colour'):
        for scene in seams:
            for percent in (50, 75):
                wrong, water = stray((scene, name, 100), (scene, name, percent), ('dry', scene), 161, name == 'colour')
                assert water > 5000 and not wrong, f'{scene} {name} at {percent}%: {len(wrong)} of {water} pixels leaked {sorted(wrong)[:12]}'
                assert all(a[3] == b[3] for x, y in zip(image[scene, name, percent], image['dry', scene]) for a, b in zip(x, y))
    for percent in (50, 75):
        wrong, water = stray(('world', 100), ('world', percent), ('dry', 'world'), W // 2, True)
        assert water > 5000 and not wrong, f'world at {percent}%: {len(wrong)} of {water} pixels leaked {sorted(wrong)[:12]}'
        assert changed(('world', 100), ('world', percent)), f'{percent}% was drawn at full size'

    # Reflection scales the view down into the water. Water seen at a glancing angle stays a mirror, as on D3D9.
    grazing, full = changed((0, 0), (0, 2)), changed((1, 0), (1, 2))
    assert len(grazing) > 50 and grazing < full, (len(grazing), len(full))
    assert max(y for _, y in grazing) < max(y for _, y in full), 'Reflection = 0 left reflections straight below'
    near = changed(('near', 0), ('near', 1))
    assert len(near) > 200 and all(y > H // 2 for _, y in near), len(near)
    print(f'Tideglass reflection sampling: three distances, fog on the whole path, {len(grazing)} of {len(full)} pixels at zero strength, no leak at 50% or 75%')
