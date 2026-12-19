"""Lights-gi AC-6 and Fog AC-5 on the GPU fixture: with the Lights, Gi and Fog gates off the layer's output equals the build from before the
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


def check_gates_off(run, write_world_geometry, fixture_dir):
    sun = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0)
    scenes = {
        'static-sun': (SUN_QUAD, dict(sun, static_shadows=125)),
        'ao-groove': (None, dict(directory=fixture_dir, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)),
        'bloom-ao': (None, dict(directory=fixture_dir, bloom_scene=True, bloom=1, ao_strength=100, haze=0, rain_lens=0, masks=0)),
        'actor-shadows': (ACTOR_QUAD, dict(sun, haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0,
                                           actor_shadows=1)),
    }
    # Fog family: the running keys (WorldFog, Godrays, FogClouds, RainFog) keep their output until the family is accepted.
    # Regional, lamp and equipment fog cannot run without evidence, so they are not golden scenes.
    fog = dict(directory=fixture_dir, ao_strength=0, haze=0)
    scenes.update({
        'fog-imported': (None, dict(fog, haze_scene='noise-terrain', worldfog=1)),
        'fog-godrays': (SUN_QUAD, dict(sun, haze_scene='static-sun-fog', static_shadows=125, worldfog=1, fogterrain=0, fognoise=0,
                                       static_shadow_far=0, godrays=1)),
        'fog-clouds': (None, dict(fog, haze_scene='rain-clouds', worldfog=0, fogclouds=1, fogclouddensity=200, rainfog=2)),
        'rain-fog': (None, dict(fog, haze_scene='rain-clouds', worldfog=1, rainfog=2)),
    })
    reference = os.environ.get('NORTHLIGHT_GATES_OFF_REFERENCE_LAYER')
    if reference:   # a sibling of the fixture layer, so the old DLL reads the same world cache and settings
        sibling = fixture_dir.parent / 'reference-layer'
        sibling.mkdir(exist_ok=True)
        for name in ('VkLayer_northlight.dll', 'VkLayer_northlight.json'):
            copy2(Path(reference) / name, sibling / name)
    digests = {} if reference else json.loads(DIGESTS.read_text(encoding='ascii'))['frames']
    written = {}
    for name, (quad, options) in scenes.items():
        if quad:
            write_world_geometry(quad, FACES)
        now, log = run(3, **options)
        assert 'LOCALLIGHTS' not in log and 'WORLDLIGHTING' not in log and 'WORLDCOMPOSITE' not in log and \
               'LOCALPROBEGI' not in log, f'{name}: a gated Lights/Gi pass ran with both gates off'
        if reference:
            old, _ = run(3, **dict(options, directory=sibling))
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
                                'Vulkan layer built from 6bdb5e0c (the four Lights/Gi scenes equal those of b022a169), with the Lights, Gi and Fog gates off.', 'frames': written}, f, indent=1)
            f.write('\n')
    else:
        print(f'gates off: {len(scenes)} scenes equal the pre-split build')
