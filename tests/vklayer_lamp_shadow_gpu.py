"""Lamp shadow cases of the layer's offscreen GPU fixture (src/vklayer/point_shadow_cubes.inl): many lamps turning into view
in one frame, and actor draws casting shadows from a lamp."""
import re
from shutil import copy2
import struct

from vklayer_fixture_files import stage_layer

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
    stage_layer(fixture_dir, layer)
    return layer, layer.parent / 'world-cache'


def write_tiles(cache, write_world_geometry, vertices, faces=FACES, **options):
    write_world_geometry(vertices, faces, cache_root=cache, **options)
    for tile in ('31_31', '31_32', '31_33', '32_31', '32_33', '33_31', '33_32', '33_33'):
        copy2(cache / 'Kalimdor/32_32.fg3', cache / f'Kalimdor/{tile}.fg3')


def darker(image, reference, limit=4):
    return sum(any(px[i] < ref[i] - limit for i in range(3)) for row, control in zip(image, reference) for px, ref in zip(row, control))


from vklayer_gpu_harness import manifest_shaders, run_parallel


def check_lamp_shadows(run, write_world_geometry, fixture_dir, out, actor_shader):
    """`actor_shader` is the hash of the actor's vertex shader, whose draws carry the light of a carried torch."""
    jobs = {}

    # Building camera: building draws pick the frame's camera, also when the game culls them on the GPU.
    original_manifest = (out / 'vklayer-shaders/manifest.txt').read_bytes()
    building_shaders = manifest_shaders('lamp-building', original_manifest.replace(b'name Diffuse_T1:2', b'name MapObjFixture:0'))
    building_methods = ('', '-indirect-indexed', '-indirect-culled')
    for method in building_methods:
        jobs[('building', method)] = (3, dict(haze_scene=f'static-sun-actor{method}', shaders_dir=building_shaders,
                                              ao_strength=0, haze=0, static_shadows=0, extra_frames=8,
                                              test_env={'NORTHLIGHT_TEST_BUILDING': '1'}))

    # Cold burst: every lamp that turns into view gets its shadow in the same frame.
    burst_layer, burst_cache = private_layer(out, fixture_dir, 'lamp-burst')
    burst_quad = [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)]
    burst_lamps = [((24, -12 + .4 * i, -4), (.3, .1, .1), 9, 40 + i) for i in range(5)]
    write_tiles(burst_cache, write_world_geometry, burst_quad)
    write_lamps(burst_cache, burst_lamps)
    burst_options = dict(directory=burst_layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0,
                         catalogue_lamps=1, point_shadow_slots=8, point_shadow_distance=48, catalogue_point_shadow='wait',
                         quality={'WorldShadows': 1, 'ShadowStrength': 0})
    jobs['burst_first'] = (3, dict(point_shadows=1, **burst_options))
    jobs['burst_settled'] = (3, dict(point_shadows=1, extra_frames=6, **burst_options))
    jobs['burst_unshadowed'] = (3, dict(point_shadows=0, **burst_options))
    # Identical lamps and triangle lists, but the left half of the source image is transparent.
    cutout_layer, cutout_cache = private_layer(out, fixture_dir, 'lamp-cutout')
    write_tiles(cutout_cache, write_world_geometry, burst_quad, cutout=True)
    write_lamps(cutout_cache, burst_lamps)
    jobs['burst_cutout'] = (3, dict(burst_options, directory=cutout_layer, point_shadows=1))

    # Adaptive refresh: a lamp that covers little of the screen keeps its shadow map for every second frame.
    for name, end in (('small', 6), ('large', 13)):
        reuse_layer, reuse_cache = private_layer(out, fixture_dir, f'lamp-reuse-{name}')
        write_tiles(reuse_cache, write_world_geometry, [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)])
        write_lamps(reuse_cache, [((24, -12, -4), (.95, 0, 0), end, 40)])
        reuse_options = dict(burst_options, directory=reuse_layer, extra_frames=20, fixed_clock=1, point_shadow_refresh_ms=0)
        jobs[('reuse', name, 'unshadowed')] = (3, dict(reuse_options, point_shadows=0))
        for adaptive, faces in ((0, 6), (1, 6), (1, 3)):
            jobs[('reuse', name, adaptive, faces)] = (3, dict(reuse_options, point_shadows=1, point_shadow_adaptive=adaptive,
                                                              point_shadow_faces_per_frame=faces))

    # Casters ahead: the casters of a lamp behind the camera are loaded before it turns into view.
    ahead_layer, ahead_cache = private_layer(out, fixture_dir, 'lamp-ahead')
    ahead_quads = [(x, right, up) for x in (26, -20) for right, up in ((-13.2, -5.2), (-10.8, -5.2), (-10.8, -2.8), (-13.2, -2.8))]
    write_tiles(ahead_cache, write_world_geometry, ahead_quads, FACES + [(4, 5, 6, 0), (4, 6, 7, 0)])
    write_lamps(ahead_cache, [((24, -12, -4), (.3, .1, .1), 9, 40), ((-18, -12, -4), (.3, .1, .1), 9, 41), ((-118, -12, -4), (.3, .1, .1), 9, 42)])
    jobs['ahead'] = (3, dict(directory=ahead_layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0,
                             catalogue_lamps=1, point_shadows=1, point_shadow_slots=8, point_shadow_distance=48,
                             catalogue_point_shadow='wait', extra_frames=4, quality={'WorldShadows': 1, 'ShadowStrength': 0},
                             test_env={'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '10'}))

    # Casters ahead async: loads that finish in different frames, or after a slot loaded the same lamp, are collected.
    async_quads = [(x, right, up) for x in (26, -32) for right, up in ((-13.2, -5.2), (-10.8, -5.2), (-10.8, -2.8), (-13.2, -2.8))]
    for key, ahead, lamps in (
        ('async_late', '42', [(24, -12, 40), (-30, -11.6, 41), (-30, -12, 42)]),
        ('async_dup', 'duplicate', [(24, -12, 40), (24, -11.6, 41), (-30, -11.6, 42), (-30, -12, 43)]),
    ):
        a_layer, a_cache = private_layer(out, fixture_dir, f'lamp-ahead-{key}')
        write_tiles(a_cache, write_world_geometry, async_quads, FACES + [(4, 5, 6, 0), (4, 6, 7, 0)])
        write_lamps(a_cache, [((x, right, -4), (.3, .1, .1), 9, source) for x, right, source in lamps])
        jobs[key] = (3, dict(directory=a_layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0,
                             catalogue_lamps=1, point_shadows=1, point_shadow_slots=8, point_shadow_distance=48, extra_frames=12,
                             quality={'WorldShadows': 1, 'ShadowStrength': 0},
                             test_env={'NORTHLIGHT_TEST_CASTERS_AHEAD': ahead, 'NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS': '10'}))

    # Full slots: every slot in use for many frames.
    slots_layer, slots_cache = private_layer(out, fixture_dir, 'lamp-slots')
    write_tiles(slots_cache, write_world_geometry, [(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)])
    write_lamps(slots_cache, [((24, -14 + .5 * (i % 8), -6 + .5 * (i // 8)), (.03, .01, .01), 9, 40 + i) for i in range(64)])
    jobs['full_slots'] = (3, dict(directory=slots_layer, haze_scene='catalogue-point-shadow', ao_strength=0, haze=0, static_shadows=0,
                                  catalogue_lamps=1, point_shadows=1, point_shadow_slots=64, point_shadow_distance=48,
                                  catalogue_point_shadow='wait', extra_frames=12, quality={'WorldShadows': 1, 'ShadowStrength': 0},
                                  test_env={'NORTHLIGHT_TEST_HOST_POOL_SETS': '32'}))

    # Actor casters across 3 independent scene setups.
    def make_actor_scene(name, right, up, lamps=None, **placement):
        layer, cache = private_layer(out, fixture_dir, name)
        write_tiles(cache, write_world_geometry, [(16, right - .5, up - .5), (16, right + .5, up - .5), (16, right + .5, up + .5),
                                                  (16, right - .5, up + .5)], **placement)
        write_lamps(cache, lamps or [((20, right, up), (.9, .5, .3), 13, 40)])
        return layer

    def actor_call(layer, actor_shadows, root, pose='static-sun-actor', env={}, frames=25, cpu_ms=0, **options):
        if cpu_ms:
            env = dict(env, NORTHLIGHT_TEST_SLOW_LAMP_ACTORS='1')
        return (3, dict(directory=layer, haze_scene=pose, local_lighting_view=1, ao_strength=0, haze=0, static_shadows=0, day_fraction=0,
                        catalogue_lamps=1, point_shadows=1, point_shadow_slots=4, point_shadow_distance=48, catalogue_point_shadow='wait',
                        actor_shadows=actor_shadows, extra_frames=frames,
                        quality={'WorldShadows': 1, 'ShadowStrength': 0, 'ActorShadowCpuMs': cpu_ms},
                        test_env={'NORTHLIGHT_TEST_ACTOR_ROOT': ','.join(map(str, root)), **env}, **options))

    a1 = make_actor_scene('lamp-actor-1', 9.5, -3)
    jobs['a1_plain'] = actor_call(a1, 0, (9.5, -6.7, 24))
    jobs['a1_cast'] = actor_call(a1, 1, (9.5, -6.7, 24))
    cull_combos = [(side, dynamic) for side in ('front', 'back') for dynamic in ('0', '1')]
    for side, dynamic in cull_combos:
        jobs[('a1_cull', side, dynamic)] = actor_call(a1, 1, (9.5, -6.7, 24),
                                                      env={'NORTHLIGHT_TEST_ACTOR_CULL': side, 'NORTHLIGHT_TEST_DYNAMIC_DEPTH': dynamic})
    jobs['a1_away'] = actor_call(a1, 1, (9.5, -6.7, 60))
    jobs['a1_limited'] = actor_call(a1, 1, (9.5, -6.7, 24), frames=60, cpu_ms=1)
    jobs['a1_watched'] = actor_call(a1, 1, (1.5, -1, 28), frames=60, cpu_ms=1)

    # A torch in the actor's hand, and no other lamp in reach. The bystander stands four yards from the torch.
    carried_layer = make_actor_scene('lamp-actor-carried', 9.5, -3, [((20, 9.5, 90), (.9, .5, .3), 13, 40)])
    carried = dict(equipment_lights=1, attached_light_shadows=1, equipment_fog_hash=actor_shader, equipment_fog_bank='valid',
                   env={'NORTHLIGHT_TEST_EQUIPMENT_POINT': '9.5,-3,20'})
    jobs['carried_plain'] = actor_call(carried_layer, 0, (9.5, -6.7, 21), **carried)
    jobs['carried_cast'] = actor_call(carried_layer, 1, (9.5, -6.7, 21), **carried)
    jobs['carried_limited'] = actor_call(carried_layer, 1, (9.5, -6.7, 21), frames=60, cpu_ms=1, **carried)
    jobs['carried_bystander'] = actor_call(carried_layer, 1, (9.5, -6.7, 24), frames=60, cpu_ms=1, **carried)

    a2 = make_actor_scene('lamp-actor-2', 9.5, -3, category=1, translation=(24, 9.5, -6.7), scene_hash='2' * 64)
    jobs['a2_placed'] = actor_call(a2, 1, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '0'})
    jobs['a2_unshadowed'] = actor_call(a2, 0, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '0'})
    jobs['a2_turned_plain'] = actor_call(a2, 0, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '1'})
    jobs['a2_turned_cast'] = actor_call(a2, 1, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_TURNED': '1'})

    a3 = make_actor_scene('lamp-actor-3', -8.7, 4.5)
    for pose in ('indexed', 'nonindexed', 'culled'):
        jobs[('a3_plain', pose)] = actor_call(a3, 0, (-8.7, 3, 24), f'static-sun-actor-indirect-{pose}')
        jobs[('a3_cast', pose)] = actor_call(a3, 1, (-8.7, 3, 24), f'static-sun-actor-indirect-{pose}',
                                             env={'NORTHLIGHT_TEST_ACTOR_INDIRECT': 'ranges'})
        if pose != 'culled':
            jobs[('a3_ranges', pose)] = actor_call(a3, 1, (-8.7, 3, 24), f'static-sun-actor-indirect-{pose}',
                                                   env={'NORTHLIGHT_TEST_ACTOR_INDIRECT': 'ranges', 'NORTHLIGHT_LAMP_UNPACKED': '1'})
            jobs[('a3_single', pose)] = actor_call(a3, 1, (-8.7, 3, 24), f'static-sun-actor-indirect-{pose}',
                                                   env={'NORTHLIGHT_TEST_ACTOR_INDIRECT': 'single'})
    for side, dynamic in cull_combos:
        jobs[('a3_cull', side, dynamic)] = actor_call(a3, 1, (-8.7, 3, 24), 'static-sun-actor-indirect-indexed',
                                                      env={'NORTHLIGHT_TEST_ACTOR_CULL': side, 'NORTHLIGHT_TEST_DYNAMIC_DEPTH': dynamic})

    # The game's culling input has a box for every draw. Only draws whose box comes near a lamp and the camera are read.
    near, far = '24,-8.7,3', '24,300,3'
    boxes = {'near': [near] * 4, 'mixed': [near] + [far] * 3, 'far': [far] * 4}
    for name, centres in boxes.items():
        jobs[('a3_boxes', name)] = actor_call(a3, 1, (-8.7, 3, 24), 'static-sun-actor-indirect-culled',
                                              env={'NORTHLIGHT_TEST_CULL_BOXES': ';'.join(centres)})

    # Kept faces: a lamp's scenery is drawn again only where an actor was. A '!' frame is recorded but never submitted.
    here, away = '9.5,-6.7,24', '9.5,-6.7,60'
    walks = {'stays': [here] * 6, 'leaves': [here] * 3 + [away], 'left': [here] * 3 + [away] * 6,
             'returns': [away] * 6 + [here], 'dropped': [here] * 3 + ['!' + away, away],
             'dropped_later': [here] * 3 + ['!' + away] + [away] * 5, 'dropped_merge': [away] * 6 + ['!' + here, away]}
    for name, steps in walks.items():
        for cast in (0, 1):
            jobs[('kept', name, cast)] = actor_call(a1, cast, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_PATH': ';'.join(steps)})

    # The camera read runs ahead of the draws, away from any building. The three placed models tell which camera drew them.
    models = [(24, 9.5, -6.7), (27, 14, -5), (22, 5, -6)]
    scenery_layer, scenery_cache = private_layer(out, fixture_dir, 'lamp-scenery')
    placements = b''
    for number, (x, right, up) in enumerate(models):
        quad = [(16, right + dx, up + 3.7 + dz) for dx, dz in ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))]
        write_world_geometry(quad, FACES, cache_root=scenery_cache, category=1, translation=(x, right, up), scene_hash=str(4 + number) * 64)
        placement = (scenery_cache / 'Kalimdor/32_32.fg3').read_bytes()[12:]
        placements += placement[:32] + struct.pack('<I', 1 + number) + placement[36:]   # an id of its own
    for column in range(31, 34):
        for row in range(31, 34):
            (scenery_cache / f'Kalimdor/{column}_{row}.fg3').write_bytes(struct.pack('<4s2I', b'FGS3', 3, len(models)) + placements)
    write_lamps(scenery_cache, [((20, 9.5, -3), (.9, .5, .3), 13, 40)])
    palettes = [f'{right},{up},{x}' for x, right, up in models]
    boxes_of = [f'{x},{right},{up}' for x, right, up in models]
    scenery_env = {'NORTHLIGHT_TEST_ACTOR_TURNED': '0', 'NORTHLIGHT_TEST_SCENERY': ';'.join(palettes[1:]),
                   'NORTHLIGHT_TEST_CULL_BOXES': ';'.join([boxes_of[0], boxes_of[1], boxes_of[0], boxes_of[2]])}
    for name, last in (('still', '0,0,0;0,0,0;0,0,0'), ('ahead', '0,0,0;0,.4,0;0,.8,0')):
        for cast in (0, 1):
            jobs[('scenery', name, cast)] = actor_call(scenery_layer, cast, (9.5, -6.7, 24), 'static-sun-actor-indirect-culled',
                                                       env={**scenery_env, 'NORTHLIGHT_TEST_LAST_CAMERAS': last})

    # One draw of several instances. In a batch instance 2 has no bones, so a draw that holds it has no position.
    ranges = {'0,2': True, '1,2': False, '2,2': False}
    range_poses = ('static-sun-actor-indirect-indexed', 'static-sun-actor-indirect-culled')
    for span in ranges:
        env = {'NORTHLIGHT_TEST_ACTOR_RANGE': span}
        jobs[('a3_range_plain', span)] = actor_call(a3, 0, (-8.7, 3, 24), range_poses[0], env=env)
        for pose in range_poses:
            jobs[('a3_range', span, pose)] = actor_call(a3, 1, (-8.7, 3, 24), pose, env=env)
    jobs['a1_range_plain'] = actor_call(a1, 0, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_RANGE': '1,2'})
    jobs['a1_range'] = actor_call(a1, 1, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_ACTOR_RANGE': '1,2'})

    # The dedicated merge pipeline against the effect host's path, over several faces of several cubes.
    many = make_actor_scene('lamp-actor-many', 9.5, -3, [
        ((20, 9.5, -3), (.3, .15, .1), 13, 40), ((22, 6.5, -4), (.1, .3, .1), 11, 41),
        ((25, 12, -3), (.1, .1, .3), 15, 42), ((21, 11, -5.5), (.2, .2, .1), 9, 43)])
    host_merge = {'NORTHLIGHT_TEST_LAMP_MERGE': 'host'}
    jobs['many_plain'] = actor_call(many, 0, (9.5, -6.7, 24))
    jobs[('merge', 'many', 'dedicated')] = actor_call(many, 1, (9.5, -6.7, 24), env={'NORTHLIGHT_TEST_HOST_POOL_SETS': '32'})
    jobs[('merge', 'many', 'host')] = actor_call(many, 1, (9.5, -6.7, 24), env=host_merge)
    jobs['merge_oom'] = actor_call(many, 1, (9.5, -6.7, 24),
                                   env={'NORTHLIGHT_TEST_REFUSE_PIPELINE_ONCE': 'lamp actor merge'})
    jobs[('merge', 'direct', 'host')] = actor_call(a1, 1, (9.5, -6.7, 24), env=host_merge)
    jobs[('merge', 'culled', 'host')] = actor_call(a3, 1, (-8.7, 3, 24), 'static-sun-actor-indirect-culled', env=host_merge)

    keys = list(jobs)
    results = dict(zip(keys, run_parallel([jobs[k] for k in keys])))

    # Assert building camera.
    for method in building_methods:
        _, log = results[('building', method)]
        assert re.search(r'FRAMESTATE fixture buildings=[1-9]\d* picked=1', log), (method, re.findall('FRAMESTATE fixture.*', log)[-3:])

    # Assert scenery camera.
    assert results[('scenery', 'still', 1)][0] == results[('scenery', 'still', 0)][0], 'a placed model cast as an actor'
    assert sum(max(px[:3]) > 8 for row in results[('scenery', 'still', 0)][0] for px in row) > 200, 'the lamp lights nothing'
    moved = [darker(results[('scenery', 'ahead', cast)][0], results[('scenery', 'still', cast)][0], 0)
             + darker(results[('scenery', 'still', cast)][0], results[('scenery', 'ahead', cast)][0], 0) for cast in (0, 1)]
    assert moved[0] > 50, 'the camera path does not move the picture'   # without actor shadows no model draw is read
    assert moved[1] == 0, f'a camera read ahead of the draws changed {moved[1]} pixels'
    print(f'scenery camera: three placed models correct a camera that is off by {moved[0]} pixels')

    # Assert cold burst.
    first, log = results['burst_first']
    refreshes = re.findall(r'POINTSHADOW refresh map=Kalimdor (.*)', log)
    assert refreshes and refreshes[0] == 'slots=5 faces=30 limit=8', refreshes
    settled, _ = results['burst_settled']
    unshadowed, _ = results['burst_unshadowed']
    shaded = darker(settled, unshadowed)
    assert shaded > 20, shaded
    assert first == settled, 'some lamps lit their first frame without a shadow'
    print(f'lamp burst: 5 lamps shadowed in their first frame, {shaded} pixels shaded')

    cutout, log = results['burst_cutout']
    assert 'POINTSHADOW refresh map=Kalimdor slots=5 faces=30' in log, log[-1200:]
    opaque_part, clear_part = darker(cutout, unshadowed), darker(settled, cutout)
    assert 5 < opaque_part < shaded and clear_part > 5, (opaque_part, clear_part, shaded)
    assert not darker(cutout, settled, 2) and not darker(unshadowed, cutout, 2), 'cutout exceeded solid or unshadowed bounds'
    print(f'lamp cutout: {opaque_part} pixels shaded and {clear_part} brighter than the solid silhouette')

    # Assert adaptive refresh.
    redraws = {}
    for name in ('small', 'large'):
        always, _ = results[('reuse', name, 0, 6)]
        assert darker(always, results[('reuse', name, 'unshadowed')][0]) > 20, name
        for adaptive, faces in ((0, 6), (1, 6), (1, 3)):
            image, log = results[('reuse', name, adaptive, faces)]
            assert image == always, f'{name}: adaptive={adaptive} faces={faces} changed the shadow of a still scene'
            redraws[name, adaptive, faces] = int(re.search(r'PACING gpu stages .*point shadow faces [\d.]+ \((\d+)\)', log)[1])
    every = redraws['small', 0, 6]
    assert every > 15, redraws
    assert every // 2 <= redraws['small', 1, 6] <= every // 2 + 1, redraws
    assert {count for key, count in redraws.items() if key != ('small', 1, 6)} == {every}, redraws
    print(f'lamp reuse: a small lamp is redrawn {redraws["small", 1, 6]} times instead of {every}, a large one every time')

    # Assert casters ahead.
    _, ahead_log = results['ahead']
    assert 'POINTSHADOW refresh map=Kalimdor slots=1' in ahead_log, ahead_log[-2400:]
    built = re.findall(r'caster cache (?:ready|rejected) map=Kalimdor id=(\d+)', ahead_log)
    assert built.count('41') == 1, f'casters loaded for lamps {built}, not once for the one behind the camera'
    assert '42' not in built, 'casters were loaded for a lamp out of the shadow distance'

    # Assert casters ahead async.
    late = re.findall(r'caster cache ready map=Kalimdor id=(\d+)', results['async_late'][1])
    duplicate = re.findall(r'caster cache ready map=Kalimdor id=(\d+)', results['async_dup'][1])
    assert set(late) == {'40', '41', '42'} and set(duplicate) == {'40', '41', '42', '43'}, \
        f'casters loaded ahead were not collected: late {late}, duplicate {duplicate}'

    # Assert full slots.
    _, slots_log = results['full_slots']
    assert 'POINTSHADOW refresh map=Kalimdor slots=64' in slots_log, slots_log[-2400:]
    assert 'descriptor set failed' not in slots_log, f"{slots_log.count('descriptor set failed')} passes lost their descriptor set"

    # Assert actor casters.
    def verify_shaded(plain, cast, log, label):
        lit = sum(max(px[:3]) > 8 for row in plain for px in row)
        assert lit > 200, f'the lamp does not light the receiver: {lit}'
        assert 'POINTSHADOW refresh map=Kalimdor slots=1' in log, log[-2400:]
        count = darker(cast, plain)
        assert count > 50, f'the actor cast no lamp shadow in {label}: {count}'
        assert 'POINTSHADOW actors active map=Kalimdor' in log, log[-2400:]
        assert all(c[i] <= p[i] + 2 for a, b in zip(cast, plain) for c, p in zip(a, b) for i in range(3)), 'an actor shadow added light'
        return count

    plain, _ = results['a1_plain']
    shaded = verify_shaded(plain, *results['a1_cast'], 'static-sun-actor')
    for side, dynamic in cull_combos:
        culled = verify_shaded(plain, *results[('a1_cull', side, dynamic)], f'static-sun-actor {side}/{dynamic}')
        assert culled >= shaded, f'culling cut the lamp shadow in static-sun-actor {side}/{dynamic}: {culled} pixels, {shaded} without it'
    assert results['a1_away'][0] == plain, 'an actor out of the lamp range was drawn into its cube'
    for key in ('a1_limited', 'a1_watched', 'carried_limited', 'carried_bystander'):
        assert 'POINTSHADOW fixture actor budget level=3' in results[key][1], f'{key} never reached the tightest radius'
    assert results['a1_limited'][0] == plain, 'an actor past the lowered shadow radius still cast from a lamp'
    assert darker(results['a1_watched'][0], plain) > 50, 'the lowered shadow radius dropped the actor the camera looks at'
    carried_plain, _ = results['carried_plain']
    carried_shaded = verify_shaded(carried_plain, *results['carried_cast'], 'the light of a carried torch')
    assert darker(results['carried_limited'][0], carried_plain) > 50, 'the lowered shadow radius dropped the carrier from the light of their own torch'
    assert darker(results['carried_bystander'][0], carried_plain) == 0, 'a bystander past the lowered shadow radius still cast from a torch'
    print(f'carried torch: its carrier shades {carried_shaded} pixels, also past the lowered shadow radius')
    assert results['a2_placed'][0] == results['a2_unshadowed'][0], 'a placed model was drawn into the cube a second time'
    verify_shaded(results['a2_turned_plain'][0], *results['a2_turned_cast'], 'turned=1')

    def drawn_faces(log):
        return [int(faces) for faces in re.findall(r'POINTSHADOW fixture faces drawn=(\d+) of 6', log)]
    for name, steps in walks.items():
        walk_plain, plain_log = results[('kept', name, 0)]
        walk_cast, walk_log = results[('kept', name, 1)]
        if steps[-1] == here:
            assert darker(walk_cast, walk_plain) == shaded, f'{name}: {darker(walk_cast, walk_plain)} pixels shaded, {shaded} without kept faces'
        else:
            assert walk_cast == walk_plain, f'{name}: {darker(walk_cast, walk_plain)} pixels keep the shadow of an actor that left'
        assert drawn_faces(plain_log)[0] == 6 and drawn_faces(plain_log)[-1] == 0, (name, drawn_faces(plain_log))
    touched = drawn_faces(results[('kept', 'stays', 1)][1])
    assert 0 < touched[-1] < 6, touched
    left = drawn_faces(results[('kept', 'left', 1)][1])
    assert left[-1] == 0, left
    print(f'kept lamp faces: {touched[-1]} of 6 are redrawn under a standing actor, none after it left')

    batched = {}
    for pose in ('indexed', 'nonindexed', 'culled'):
        batched[pose] = verify_shaded(results[('a3_plain', pose)][0], *results[('a3_cast', pose)], f'static-sun-actor-indirect-{pose}')
        # Of the batch's four draws, only the one without bones is left out.
        assert re.search(r'POINTSHADOW actors active .* draws=3 ', results[('a3_cast', pose)][1]), (pose, re.findall('POINTSHADOW actors.*', results[('a3_cast', pose)][1]))
        if pose != 'culled':
            packed, packed_log = results[('a3_cast', pose)]
            grouped, log = results[('a3_ranges', pose)]
            assert re.search(rf'ACTORSHADOW group indexed={int(pose == "indexed")} records=3 saved=1', packed_log), pose
            assert packed == grouped, f'{pose} packed indirect draws changed lamp shadow pixels'
            singles, single_log = results[('a3_single', pose)]
            pattern = rf'ACTORSHADOW range indexed={int(pose == "indexed")} first=\d+ records=(\d+)'
            lengths = list(map(int, re.findall(pattern, log)))
            assert lengths and max(lengths) > 1, (pose, lengths[:20])
            assert set(re.findall(pattern, single_log)) == {'1'}, pose
            assert grouped == singles, f'{pose} indirect ranges changed lamp shadow pixels'
    verify_shaded(results['a1_range_plain'][0], *results['a1_range'], 'a direct draw of two instances')
    assert re.search(r'POINTSHADOW actors active .* draws=1 ', results['a1_range'][1])
    for span, readable in ranges.items():
        range_plain, _ = results[('a3_range_plain', span)]
        for pose in range_poses:
            image, log = results[('a3_range', span, pose)]
            if readable:
                verify_shaded(range_plain, image, log, f'{pose} instances {span}')
                assert re.search(r'POINTSHADOW actors active .* draws=1 ', log), (pose, re.findall('POINTSHADOW actors.*', log))
            else:
                assert image == range_plain and 'POINTSHADOW actors active' not in log, f'{pose} drew instances {span} without a position'
    def culled_draws(log):
        return re.findall(r'POINTSHADOW actors active .* draws=(\d+) culled=(\d+) of', log)
    unboxed, unboxed_log = results[('a3_cast', 'culled')]
    boxed = {name: results[('a3_boxes', name)] for name in boxes}
    assert culled_draws(unboxed_log) == culled_draws(boxed['near'][1]) == [('3', '4')], culled_draws(boxed['near'][1])
    assert boxed['near'][0] == unboxed, 'boxes near the lamp changed its shadow'
    assert culled_draws(boxed['mixed'][1]) == [('1', '1')], ('draws far from the lamp were read', culled_draws(boxed['mixed'][1]))
    verify_shaded(results[('a3_plain', 'culled')][0], *boxed['mixed'], 'the draw whose box is near')
    assert boxed['far'][0] == results[('a3_plain', 'culled')][0] and not culled_draws(boxed['far'][1]), 'draws far from the lamp were read'
    print('lamp actor boxes: 3 of 4 culled draws are skipped by their box, the near one still casts')
    batched_plain, _ = results[('a3_plain', 'indexed')]
    for side, dynamic in cull_combos:
        culled = verify_shaded(batched_plain, *results[('a3_cull', side, dynamic)], f'static-sun-actor-indirect-indexed {side}/{dynamic}')
        assert culled >= batched['indexed'], f'culling cut the lamp shadow in indirect-indexed {side}/{dynamic}: {culled} pixels, {batched["indexed"]} without it'
    print(f'lamp actors: {shaded} pixels shaded by a direct draw, {batched} by batched ones')

    results[('merge', 'direct', 'dedicated')] = results['a1_cast']
    results[('merge', 'culled', 'dedicated')] = results[('a3_cast', 'culled')]
    merged = {}
    for scene in ('many', 'direct', 'culled'):
        (image, log), (host_image, host_log) = (results[('merge', scene, path)] for path in ('dedicated', 'host'))
        lines = [re.search(r'POINTSHADOW actors active (.*) merge=(\w+)', text) for text in (log, host_log)]
        assert all(lines) and [line[2] for line in lines] == ['dedicated', 'host'], (scene, lines)
        assert lines[0][1] == lines[1][1], f'{scene}: the merge paths drew different faces: {lines[0][1]} and {lines[1][1]}'
        assert image == host_image, f'{scene}: {darker(image, host_image, 0) + darker(host_image, image, 0)} pixels differ between the merge paths'
        merged[scene] = int(re.search(r'faces=(\d+)', lines[0][1])[1])
    fallback, log = results['merge_oom']
    assert 'POINTSHADOW actor merge unavailable r=-2' in log, log[-2400:]
    assert re.search(r'POINTSHADOW actors active .* merge=host', log), log[-2400:]
    assert fallback == results[('merge', 'many', 'dedicated')][0], 'an allocation failure changed the actor shadows'
    shaded = darker(results[('merge', 'many', 'dedicated')][0], results['many_plain'][0])
    assert 'lamps=4 ' in results[('merge', 'many', 'dedicated')][1] and shaded > 50, shaded
    print(f'lamp actor merges: faces {merged} match the effect host path, {shaded} pixels shaded by 4 lamps')
