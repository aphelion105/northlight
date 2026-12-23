"""Lamp shadow cases of the layer's offscreen GPU fixture (src/vklayer/point_shadow_cubes.inl): many lamps turning into view
in one frame, and actor draws casting shadows from a lamp."""
import re
from shutil import copy2
import struct

W, H = 320, 180
FACES = [(0, 1, 2, 0), (0, 2, 3, 0)]
CAST_SHADOW = 2


def write_lamps(cache, lamps):
    """Each lamp is (position, colour, end, id)."""
    (cache / 'lights').mkdir(parents=True, exist_ok=True)
    (cache / 'lights/Kalimdor.fgl').write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, len(lamps)) + b''.join(
        struct.pack('<8fQII', *position, *colour, 1, end, source, 3, CAST_SHADOW) for position, colour, end, source in lamps))


def private_layer(out, fixture_dir, name):
    """A copy of the fixture layer with its own world cache."""
    layer = out / name / 'northlight'
    layer.mkdir(parents=True, exist_ok=True)
    for item in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
        copy2(fixture_dir / item, layer / item)
    return layer, layer.parent / 'world-cache'


def write_tiles(cache, write_world_geometry, vertices, faces=FACES, **options):
    write_world_geometry(vertices, faces, cache_root=cache, **options)
    for tile in ('31_31', '31_32', '31_33', '32_31', '32_33', '33_31', '33_32', '33_33'):
        copy2(cache / 'Kalimdor/32_32.fg3', cache / f'Kalimdor/{tile}.fg3')


def darker(image, reference, limit=4):
    return sum(any(px[i] < ref[i] - limit for i in range(3)) for row, control in zip(image, reference) for px, ref in zip(row, control))


def check_cold_burst(run, write_world_geometry, fixture_dir, out):
    """Every lamp that turns into view gets its shadow in the same frame."""
    layer, cache = private_layer(out, fixture_dir, 'lamp-burst')
    write_tiles(cache, write_world_geometry, [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)])
    write_lamps(cache, [((24, -12 + .4 * i, -4), (.3, .1, .1), 9, 40 + i) for i in range(5)])
    options = dict(directory=layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0, catalogue_lamps=1,
                   point_shadow_slots=8, point_shadow_distance=48, catalogue_point_shadow='wait',
                   quality={'WorldShadows': 1, 'ShadowStrength': 0})
    first, log = run(3, point_shadows=1, **options)
    refreshes = re.findall(r'POINTSHADOW refresh map=Kalimdor (.*)', log)
    assert refreshes and refreshes[0] == 'slots=5 faces=30 limit=8', refreshes
    settled, _ = run(3, point_shadows=1, extra_frames=30, **options)
    unshadowed, _ = run(3, point_shadows=0, **options)
    shaded = darker(settled, unshadowed)
    assert shaded > 20, shaded
    assert first == settled, 'some lamps lit their first frame without a shadow'
    print(f'lamp burst: 5 lamps shadowed in their first frame, {shaded} pixels shaded')


def check_casters_ahead(run, write_world_geometry, fixture_dir, out):
    """The casters of a lamp behind the camera are loaded before it turns into view."""
    layer, cache = private_layer(out, fixture_dir, 'lamp-ahead')
    quads = [(x, right, up) for x in (26, -20) for right, up in ((-13.2, -5.2), (-10.8, -5.2), (-10.8, -2.8), (-13.2, -2.8))]
    write_tiles(cache, write_world_geometry, quads, FACES + [(4, 5, 6, 0), (4, 6, 7, 0)])
    write_lamps(cache, [((24, -12, -4), (.3, .1, .1), 9, 40), ((-18, -12, -4), (.3, .1, .1), 9, 41), ((-118, -12, -4), (.3, .1, .1), 9, 42)])
    _, log = run(3, directory=layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0, catalogue_lamps=1,
                 point_shadows=1, point_shadow_slots=8, point_shadow_distance=48, catalogue_point_shadow='wait', extra_frames=4,
                 quality={'WorldShadows': 1, 'ShadowStrength': 0})
    assert 'POINTSHADOW refresh map=Kalimdor slots=1' in log, log[-2400:]
    built = re.findall(r'caster cache (?:ready|rejected) map=Kalimdor id=(\d+)', log)
    assert built.count('41') == 1, f'casters loaded for lamps {built}, not once for the one behind the camera'
    assert '42' not in built, 'casters were loaded for a lamp out of the shadow distance'


def check_casters_ahead_async(run, write_world_geometry, fixture_dir, out):
    """Loads that finish in different frames, or after a slot loaded the same lamp, are collected and free their loader."""
    layer, cache = private_layer(out, fixture_dir, 'lamp-ahead-async')
    quads = [(x, right, up) for x in (26, -32) for right, up in ((-13.2, -5.2), (-10.8, -5.2), (-10.8, -2.8), (-13.2, -2.8))]
    write_tiles(cache, write_world_geometry, quads, FACES + [(4, 5, 6, 0), (4, 6, 7, 0)])

    def loaded(ahead, lamps):
        write_lamps(cache, [((x, right, -4), (.3, .1, .1), 9, source) for x, right, source in lamps])
        _, log = run(3, directory=layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0, catalogue_lamps=1,
                     point_shadows=1, point_shadow_slots=8, point_shadow_distance=48, extra_frames=30,
                     quality={'WorldShadows': 1, 'ShadowStrength': 0}, test_env={'NORTHLIGHT_TEST_CASTERS_AHEAD': ahead})
        return re.findall(r'caster cache ready map=Kalimdor id=(\d+)', log)

    # Lamp 42 finishes well after 41, when no lamp is left to load.
    late = loaded('42', [(24, -12, 40), (-30, -11.6, 41), (-30, -12, 42)])
    # The slots of 40 and 41 finish first. Both loaders are then needed for the lamps behind the camera.
    duplicate = loaded('duplicate', [(24, -12, 40), (24, -11.6, 41), (-30, -11.6, 42), (-30, -12, 43)])
    assert set(late) == {'40', '41', '42'} and set(duplicate) == {'40', '41', '42', '43'}, \
        f'casters loaded ahead were not collected: late {late}, duplicate {duplicate}'


def check_full_slots(run, write_world_geometry, fixture_dir, out):
    """Every slot in use for many frames: no lamp may lose its shadow pass, or it shines through walls for a frame."""
    layer, cache = private_layer(out, fixture_dir, 'lamp-slots')
    write_tiles(cache, write_world_geometry, [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)])
    write_lamps(cache, [((24, -14 + .5 * (i % 8), -6 + .5 * (i // 8)), (.03, .01, .01), 9, 40 + i) for i in range(64)])
    _, log = run(3, directory=layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0, catalogue_lamps=1,
                 point_shadows=1, point_shadow_slots=64, point_shadow_distance=48, catalogue_point_shadow='wait', extra_frames=12,
                 quality={'WorldShadows': 1, 'ShadowStrength': 0}, test_env={'NORTHLIGHT_TEST_HOST_POOL_SETS': '32'})
    assert 'POINTSHADOW refresh map=Kalimdor slots=64' in log, log[-2400:]
    assert 'descriptor set failed' not in log, f"{log.count('descriptor set failed')} passes lost their descriptor set"


def check_actor_casters(run, write_world_geometry, fixture_dir, out):
    """The fixture's actor quad stands between a lamp and the receiver."""
    layer, cache = private_layer(out, fixture_dir, 'lamp-actor')

    def scene(right, up, **placement):
        # The quad behind the lamp gives it casters in range without a shadow on the receiver.
        write_tiles(cache, write_world_geometry, [(16, right - .5, up - .5), (16, right + .5, up - .5), (16, right + .5, up + .5),
                                                  (16, right - .5, up + .5)], **placement)
        write_lamps(cache, [((20, right, up), (.9, .5, .3), 13, 40)])

    def render(actor_shadows, root, pose='static-sun-actor', env={}, frames=30, cpu_ms=0):
        # The view shows the lamps' light alone.
        return run(3, directory=layer, haze_scene=pose, local_lighting_view=1, ao_strength=0, haze=0, static_shadows=0, day_fraction=0,
                   catalogue_lamps=1, point_shadows=1, point_shadow_slots=4, point_shadow_distance=48, catalogue_point_shadow='wait',
                   actor_shadows=actor_shadows, extra_frames=frames,
                   quality={'WorldShadows': 1, 'ShadowStrength': 0, 'ActorShadowCpuMs': cpu_ms},
                   test_env={'NORTHLIGHT_TEST_ACTOR_ROOT': ','.join(map(str, root)), **env})

    def shaded_by_actor(root, pose='static-sun-actor', env={}):
        plain, _ = render(0, root, pose, env)
        lit = sum(max(px[:3]) > 8 for row in plain for px in row)
        assert lit > 200, f'the lamp does not light the receiver: {lit}'
        cast, log = render(1, root, pose, env)
        assert 'POINTSHADOW refresh map=Kalimdor slots=1' in log, log[-2400:]
        shaded = darker(cast, plain)
        assert shaded > 50, f'the actor cast no lamp shadow in {pose} {env}: {shaded}'
        assert 'POINTSHADOW actors active map=Kalimdor' in log, log[-2400:]
        assert all(c[i] <= p[i] + 2 for a, b in zip(cast, plain) for c, p in zip(a, b) for i in range(3)), 'an actor shadow added light'
        return plain, shaded

    def check_culled(root, pose, expected):
        # The cube faces are mirrored to the camera, so a culled side must not decide whether an actor casts.
        for side in ('front', 'back'):
            for dynamic in ('0', '1'):
                env = {'NORTHLIGHT_TEST_ACTOR_CULL': side, 'NORTHLIGHT_TEST_DYNAMIC_DEPTH': dynamic}
                _, culled = shaded_by_actor(root, pose, env)
                # An actor culled from the view hides none of its shadow, so more of it can show.
                assert culled >= expected, f'culling cut the lamp shadow in {pose} {env}: {culled} pixels, {expected} without it'

    # The roots are in view space: right, up, forward.
    scene(9.5, -3)
    plain, shaded = shaded_by_actor((9.5, -6.7, 24))
    check_culled((9.5, -6.7, 24), 'static-sun-actor', shaded)
    away, _ = render(1, (9.5, -6.7, 60))
    assert away == plain, 'an actor out of the lamp range was drawn into its cube'
    # Over its CPU target the layer lowers the actor radius below this actor's 27 yards within two seconds.
    limited, _ = render(1, (9.5, -6.7, 24), frames=60, cpu_ms=1)
    assert limited == plain, 'an actor past the lowered shadow radius still cast from a lamp'
    # The camera looks at the player, who keeps the shadow however low the radius goes.
    watched, _ = render(1, (1.5, -1, 28), frames=60, cpu_ms=1)
    assert darker(watched, plain) > 50, 'the lowered shadow radius dropped the actor the camera looks at'
    # A model of the world cache is in the cube already. Drawn again as an actor, a lamp's own lantern would block all its light.
    scene(9.5, -3, category=1, translation=(24, 9.5, -6.7), scene_hash='2' * 64)
    placed, _ = render(1, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '0'})
    unshadowed, _ = render(0, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '0'})
    assert placed == unshadowed, 'a placed model was drawn into the cube a second time'
    shaded_by_actor((9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '1'})   # someone standing on its origin
    scene(-8.7, 4.5)
    batched = {pose: shaded_by_actor((-8.7, 3, 24), f'static-sun-actor-indirect-{pose}')[1] for pose in ('indexed', 'nonindexed', 'culled')}
    check_culled((-8.7, 3, 24), 'static-sun-actor-indirect-indexed', batched['indexed'])
    print(f'lamp actors: {shaded} pixels shaded by a direct draw, {batched} by batched ones')


def check_building_camera(run, out):
    """Building draws pick the frame's camera, also when the game culls them on the GPU."""
    manifest = out / 'vklayer-shaders/manifest.txt'
    original = manifest.read_bytes()
    manifest.write_bytes(original.replace(b'name Diffuse_T1:2', b'name MapObjFixture:0'))
    try:
        for method in ('', '-indirect-indexed', '-indirect-culled'):
            _, log = run(3, haze_scene=f'static-sun-actor{method}', ao_strength=0, haze=0, static_shadows=0, extra_frames=8,
                         test_env={'NORTHLIGHT_TEST_BUILDING': '1'})
            assert re.search(r'FRAMESTATE fixture buildings=[1-9]\d* picked=1', log), (method, re.findall('FRAMESTATE fixture.*', log)[-3:])
    finally:
        manifest.write_bytes(original)


def check_lamp_shadows(run, write_world_geometry, fixture_dir, out):
    check_building_camera(run, out)
    check_cold_burst(run, write_world_geometry, fixture_dir, out)
    check_casters_ahead(run, write_world_geometry, fixture_dir, out)
    check_casters_ahead_async(run, write_world_geometry, fixture_dir, out)
    check_full_slots(run, write_world_geometry, fixture_dir, out)
    check_actor_casters(run, write_world_geometry, fixture_dir, out)
