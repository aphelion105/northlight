"""Probe GI with its first hits traced by the graphics card, over many frames and without waiting for the solver."""
import math
import re

from vklayer_gpu_harness import private_layer, write_world_geometry

# The picture is still settling for a while after the lighting is complete, with the CPU alone too.
FRAMES = 400
CASES = {
    'cpu': {},
    'gpu': {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1'},
    'submit2': {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_TEST_SUBMIT2': '1'},
    'empty-index': {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_TEST_RAY_QUERY': 'empty-index'},
    # The second device starts while the first still exists, then draws just as many frames on its own.
    'recreated': {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_TEST_RECREATE_DEVICE': '1'},
    # Each camera is a new window, so a pass is cancelled while its batch is out. Every other one also needs new geometry.
    # Only x <= 0 lies in the tile that has geometry.
    'moving': {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_VKLAYER_GI_MEASURE': '1',
               'NORTHLIGHT_TEST_LAST_CAMERAS': ';'.join(f'{x},0,0' for x in range(-16, -26 * 16, -16) for _ in range(3))},
}


def write_valley():
    """A wall that lights the receiver, between bumpy ground and a patchy roof."""
    points = [(-5, -24, -18), (-5, 24, -18), (-5, 24, 18), (-5, -24, 18)]
    side, step = 120, 3
    for level, bump in ((-22, 3), (24, 5)):
        for row in range(side):
            for column in range(side):
                if level > 0 and (row + column) % 2:
                    continue
                x, y = (row - side / 2) * step, (column - side / 2) * step
                points += [(px, py, level + bump * math.sin(px * .7) * math.cos(py * .9))
                           for px, py in ((x, y), (x + step, y), (x + step, y + step), (x, y + step))]
    faces = [(i + a, i + b, i + c, 0) for i in range(0, len(points), 4) for a, b, c in ((0, 1, 2), (0, 2, 3))]
    directory, cache = private_layer('probe-valley')
    write_world_geometry(points, faces, normal=(1, 0, 0), cache_root=cache)
    return directory


def difference(a, b):
    return max(abs(p[i] - q[i]) for row, other in zip(a, b) for p, q in zip(row, other) for i in range(3))


def check_ray_query_gi(run_parallel):
    # The window sits ahead of the camera, so the probes in view are not among the nearest ones, which the CPU always solves.
    options = dict(directory=write_valley(), haze_scene='ray-query-gi', ao_strength=0, haze=0, static_shadows=0,
                   catalogue_lamps=0, probe_gi=1, gi_threads=1, gi_rays=64, gi_bounces=3, gi_probe_ahead=48, extra_frames=FRAMES)

    def run(*names):
        jobs = [(3, dict(options, test_env=dict(CASES[name], NORTHLIGHT_TEST_PROBE_GROUP_MS='4'))) for name in names]
        return dict(zip(names, run_parallel(jobs)))

    runs = run('cpu', 'gpu')
    logs = {name: log for name, (_, log) in runs.items()}
    assert not re.search('GIRAYTRACE|GIRAYLIT|GIRAYBATCH', logs['cpu']), logs['cpu'][-1500:]
    if 'GIRAYQUERY available' not in logs['gpu']:
        print('no ray query support: probe GI frames were not traced on the graphics card')
        return
    # A device without ray queries may also lack the synchronization2 extension that submit2 needs.
    runs |= run('submit2', 'empty-index', 'moving', 'recreated')
    logs = {name: log for name, (_, log) in runs.items()}
    for name in ('gpu', 'submit2', 'empty-index', 'moving'):
        log = logs[name]
        assert 'GIRAYTRACE off' not in log, (name, log[-2000:])
        ended = re.search(r'GIRAYTRACE ended builds=(\d+) submitted=(\d+) answered=(\d+)', log)
        assert ended, (name, log[-2000:])
        builds, submitted, answered = map(int, ended.groups())
        assert submitted > 1 and answered, (name, ended[0])
        prepared = log.count('GIRAYINDEX')
        if name == 'moving':   # the last index may come too late for a batch
            assert 1 < builds <= prepared, (name, ended[0], prepared, 'the geometry was never replaced')
        else:
            assert builds == prepared, (name, ended[0], 'an index was built again')
    for name in ('gpu', 'submit2', 'empty-index'):
        log = logs[name]
        assert re.search(r'LOCALPROBEGI upload .* complete=1', log), (name, 'the frames ran out before the lighting was complete', log[-2000:])
        # The same probe from the hits the solver used, through the upload, to a later frame that draws from it.
        lit = re.search(r'GIRAYLIT pass=(\d+) probe=\S+ gpuHits=([1-9]\d*) uploaded=(\d+) drawn=(\d+)', log)
        assert lit, (name, 'no GPU hit reached a frame', log[-2000:])
        assert int(lit[3]) <= int(lit[4]), lit[0]
        batch = re.search(rf'GIRAYBATCH pass={lit[1]} offered=\d+ probes=\d+ supplied=([1-9]\d*) ', log)
        assert batch, (name, lit[0], log[-2000:])
        print(f'{name}: {lit[0]}; {batch[0]}')
    log = logs['recreated']
    ended = [tuple(map(int, counts)) for counts in re.findall(r'GIRAYTRACE ended builds=(\d+) submitted=(\d+) answered=(\d+)', log)]
    assert 'GIRAYTRACE off' not in log and log.count('GIRAYQUERY available') == 2, log[-2000:]
    assert len(ended) == 2 and all(builds and submitted > 1 and answered for builds, submitted, answered in ended), (ended, log[-2000:])
    assert len(re.findall(r'GIRAYLIT pass=\d+ probe=\S+ gpuHits=[1-9]', log)) == 2, ('a device never drew from a GPU hit', log[-2000:])
    print(f'recreated: {ended}')
    assert 'cancelled' in logs['moving'], logs['moving'][-2000:]
    cpu = runs['cpu'][0]
    worst = {name: difference(runs[name][0], cpu) for name in ('gpu', 'submit2', 'empty-index', 'recreated')}
    print(f'difference from the CPU picture: {worst}')
    assert max(worst['gpu'], worst['submit2'], worst['recreated']) <= 1, worst
    assert worst['empty-index'] > 3, 'wrong answers from the GPU did not change the picture, so it never used them'
