"""Lights-gi AC-6 on the GPU fixture: with the Lights and Gi gates off the layer's output equals the build from before the
Lights/Gi split (commit b022a169, the parent of 6075cad0), with Directional shadows, AO and bloom as accepted.

The reference is a digest of the raw frame per scene (tests/fixtures/vklayer_gates_off_sha256.json), taken from that commit's fixture
layer run by the current vklayer-gpu.exe and shaders. Frames come from this machine's GPU and driver: if a different device
rounds differently, regenerate the digests from the old layer, as follows. Build that commit's layer with
NORTHLIGHT_VKLAYER_GPU_FIXTURE (scripts/build_vulkan_layer.py `build(out, cxx_flags=...)` in a `git worktree`) and run the suite
once with NORTHLIGHT_GATES_OFF_REFERENCE_LAYER=<that layer directory>: the digests are rewritten and the max/mean channel
differences of the two builds are printed."""
import hashlib
import json
import os
from pathlib import Path
from shutil import copy2

DIGESTS = Path(__file__).resolve().parent / 'fixtures' / 'vklayer_gates_off_sha256.json'
SUN_QUAD = [(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)]
ACTOR_QUAD = [(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)]
FACES = [(0, 1, 2, 0), (0, 2, 3, 0)]


def frame_bytes(pixels):
    return bytes(v for row in pixels for px in row for v in px)


from vklayer_gpu_harness import private_layer, run_parallel


def check_gates_off(run, write_world_geometry, fixture_dir):
    sun_layer, sun_cache = private_layer('golden-static-sun', source_dir=fixture_dir)
    write_world_geometry(SUN_QUAD, FACES, cache_root=sun_cache)
    actor_layer, actor_cache = private_layer('golden-actor-shadows', source_dir=fixture_dir)
    write_world_geometry(ACTOR_QUAD, FACES, cache_root=actor_cache)
    sun = dict(haze_scene='static-sun', ao_strength=0, haze=0)
    scenes = {
        'static-sun': dict(sun, directory=sun_layer, static_shadows=125),
        'ao-groove': dict(directory=fixture_dir, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0),
        'bloom-ao': dict(directory=fixture_dir, bloom_scene=True, bloom=1, ao_method=0,
                         ao_strength=100, haze=0, rain_lens=0, masks=0),
        'actor-shadows': dict(sun, directory=actor_layer, haze_scene='static-sun-actor', static_shadows=125,
                              static_shadow_far=0, actor_shadows=1),
    }
    reference = os.environ.get('NORTHLIGHT_GATES_OFF_REFERENCE_LAYER')
    digests = {} if reference else json.loads(DIGESTS.read_text(encoding='ascii'))['frames']
    names = list(scenes)
    calls = [(3, scenes[name]) for name in names]
    if reference:
        ref_layers = {}
        for name in names:
            base = scenes[name]['directory'].parent
            sibling = base / 'reference-layer'
            sibling.mkdir(exist_ok=True)
            for fname in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
                copy2(Path(reference) / fname, sibling / fname)
            ref_layers[name] = sibling
        calls += [(3, dict(scenes[name], directory=ref_layers[name])) for name in names]
    outputs = run_parallel(calls)
    now_outputs = outputs[:len(names)]
    old_outputs = outputs[len(names):] if reference else [None] * len(names)
    written = {}
    for name, (now, log), old_pair in zip(names, now_outputs, old_outputs):
        assert 'LOCALLIGHTS' not in log and 'WORLDLIGHTING' not in log and 'WORLDCOMPOSITE' not in log and \
               'LOCALPROBEGI' not in log, f'{name}: a gated Lights/Gi pass ran with both gates off'
        if reference:
            old, _ = old_pair
            diff = [abs(a - b) for ra, rb in zip(now, old) for pa, pb in zip(ra, rb) for a, b in zip(pa, pb)]
            print(f'gates off {name}: current vs pre-split build max {max(diff)}, mean {sum(diff)/len(diff):.6f}, '
                  f'{sum(d > 0 for d in diff)} of {len(diff)} channels differ')
            written[name] = hashlib.sha256(frame_bytes(old)).hexdigest()
        else:
            assert hashlib.sha256(frame_bytes(now)).hexdigest() == digests[name], \
                f'gates off {name}: the frame differs from the pre-split build'
    if reference:
        with open(DIGESTS, 'w', newline='\n', encoding='ascii') as f:
            json.dump({'about': 'sha256 of the raw BGRA fixture frames (tests/vklayer_golden_gpu.py) rendered by the '
                                'Vulkan layer built from 6bdb5e0c (the four Lights/Gi scenes equal those of b022a169), with the Lights and Gi gates off. Fog is accepted, so it has no golden scenes.', 'frames': written}, f, indent=1)
            f.write('\n')
    else:
        print(f'gates off: {len(scenes)} scenes equal the pre-split build')
