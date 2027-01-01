#!/usr/bin/env python3
# northlight-test: requires=client,stormlib,windows-exe,zig,vulkan shared-build=vklayer_gpu_build.py
"""Play the installed star and aurora shaders with real BC3 sky art in one mixed indirect call."""
from hashlib import sha256
from pathlib import Path

from vklayer_gpu_harness import (SKY_ROWS, W, fp, manifest_shaders, out, private_layer, run, shaders,
                                 validation_logs, vk_validation)

fp.use_source_modules()
from build_sky_material_catalog import fnv, texture_mip_data  # noqa: E402
from mpq import Archive  # noqa: E402
from world_scene_builder import Assets  # noqa: E402


def sky_sources(path):
    yield assets.read(path)
    # The optional aurora art pack may be parked outside the active archive chain.
    backup = fp.client_root() / 'Data' / 'backup' / 'patch-E.mpq'
    if backup.is_file():
        with Archive(backup) as archive:
            if not archive.has(path):
                return
            blob = archive.read(path)
        yield blob


def art(name, identity):
    path = 'environments\\stars\\' + name + '.blp'
    for blob in sky_sources(path):
        for data, fmt, _, _ in texture_mip_data(blob, path):
            if fmt == 0x35545844 and fnv(data) == identity:
                target = out / (name + '.bc3')
                target.write_bytes(data)
                return str(target)
    raise AssertionError(f'No reviewed mip of {name} in the client')


def programs(key, vertex, pixel, vs, ps, vertex_sha, pixel_sha):
    src = Path(fp.client_root()) / 'VulkanShaders'
    vertex_code = (src / 'vertex' / (vertex + '.spv')).read_bytes()
    pixel_code = (src / 'pixel' / (pixel + '.spv')).read_bytes()
    assert sha256(vertex_code).hexdigest() == vertex_sha
    assert sha256(pixel_code).hexdigest() == pixel_sha
    # Change one debug symbol. This keeps the control shader functionally
    # identical and removes only its membership in the approved sky pair.
    unlisted = vertex_code.replace(b'ReadVertexReg', b'TestVertexReg', 1)
    assert unlisted != vertex_code
    manifest = (shaders / 'manifest.txt').read_bytes() + (
        f'\nrecord {vertex} vertex vs_3_0 hdr-sky.vert.spv\nname {vs}\n'
        f'record a0000000000000000000000000000000 vertex vs_3_0 hdr-unlisted.vert.spv\nname {vs}\n'
        f'record {pixel} pixel ps_3_0 hdr-sky.frag.spv\nname {ps}\n').encode('ascii')
    folder = manifest_shaders(key, manifest)
    for name, code in [('hdr-sky.vert', vertex_code), ('hdr-unlisted.vert', unlisted), ('hdr-sky.frag', pixel_code)]:
        (folder / (name + '.spv')).write_bytes(code)
    return folder


assets = Assets(fp.client_root())
star = art('stars', 0xc611b776ad2e440e)
ribbon = art('auroralight_palegold', 0x13d7cc176f264193)
mask = art('auroramask_b_orange', 0x5f9b4767929f6573)
stars = programs('star', '089abea1c8a391a0f0f946dbca2d42bc', '94998988c219f84b165ba6b13e021739',
                 'Diffuse_T1:0', 'Combiners_Mod:0',
                 'f0e4528c1d0ee0a0a1f0907ed754b14271880111fe2afba808a8b97d0a8dc60f',
                 'b122a1b25e98877bdb63c5638c451269d1561649dac5e419c645fb4d5ff361df')
aurora = programs('ribbon', 'f76d4dc0ce4be64a5d4a103b7e58ad11', '104f8e57582256fa22cbe5e0837c178e',
                  'Diffuse_T1_T2:10', 'Combiners_Mod_Mod2x:0',
                  'ecc21f1d303ef38abd000d946466699d92e56bc9fd045e50a4cf84452c61fd8f',
                  '63058149c229a238830d57d2a0cc1d05adb30d2f86fbf3cac013741ba8f1f1db')
from vklayer_gpu_harness import run_parallel
layer, _ = private_layer('hdr-sky')
hdr_ini = (
    '[Renderer]\nHDRPipelineVersion=2\nExperimentalHDR=1\nHDRExposureMode=Manual\nHDRExposure=-2\n'
    'HDRBloomStrength=0\nHDRPaperWhite=80\nHDRLegacyExpansion=0\nHDRDeband=0\n'
)
calls = []
keys = []
for mode in ('fade', 'add', 'aurora'):
    is_ribbon = mode == 'aurora'
    base_options = dict(directory=layer, haze_scene='catalogue-lamps', ao_strength=0, haze=0, static_shadows=0,
                        catalogue_lamps=0, extra_frames=1, fixed_clock=1, shaders_dir=aurora if is_ribbon else stars)
    params = dict(NORTHLIGHT_VKLAYER_EVIDENCE='0', NORTHLIGHT_TEST_HDR_LIGHTING='1',
                  NORTHLIGHT_TEST_HDR_SKY=mode, NORTHLIGHT_TEST_HDR_SKY_ART=ribbon if is_ribbon else star,
                  NORTHLIGHT_TEST_HDR_SKY_MASK=mask)
    variants = [
        ('reference', dict(params, NORTHLIGHT_TEST_SKY_UNLISTED='1')),
        ('frame', params),
        ('separate', dict(params, NORTHLIGHT_TEST_SKY_DIRECT='1')),
        ('bound', dict(params, NORTHLIGHT_TEST_SKY_DIRECT='1', NORTHLIGHT_TEST_SKY_BOUND='1')),
        ('masked', dict(params, NORTHLIGHT_TEST_SKY_KILL='1')),
        ('native_masked', dict(params, NORTHLIGHT_TEST_SKY_KILL='1', NORTHLIGHT_TEST_SKY_UNLISTED='1')),
    ]
    if mode == 'fade':
        dynamic = dict(params, NORTHLIGHT_TEST_DYNAMIC_DEPTH='1')
        variants += [
            ('dyn_indirect', dynamic),
            ('dyn_direct', dict(dynamic, NORTHLIGHT_TEST_SKY_DIRECT='1')),
            ('stack_cloud_lit', dict(params, NORTHLIGHT_TEST_SKY_STACK='cloud')),
            ('stack_cloud_base', dict(params, NORTHLIGHT_TEST_SKY_STACK='cloud', NORTHLIGHT_TEST_SKY_UNLISTED='1')),
            ('stack_star_lit', dict(params, NORTHLIGHT_TEST_SKY_STACK='star')),
            ('stack_star_base', dict(params, NORTHLIGHT_TEST_SKY_STACK='star', NORTHLIGHT_TEST_SKY_UNLISTED='1')),
        ]
    for label, env in variants:
        sroot = out / f'hdr-sky-{mode}-{label}'
        sroot.mkdir(parents=True, exist_ok=True)
        (sroot / 'northlight-renderer.ini').write_text(hdr_ini, encoding='ascii')
        keys.append((mode, label))
        calls.append((3, dict(base_options, settings_root=sroot, test_env=env)))
results = dict(zip(keys, run_parallel(calls)))
for mode in ('fade', 'add', 'aurora'):
    reference, _ = results[(mode, 'reference')]
    frame, log = results[(mode, 'frame')]
    assert 'HDR fixture linearLighting=0 output=1' in log, log[-1000:]
    assert 'HDR sky emission draws=' in log, log[-1000:]
    separate, direct_log = results[(mode, 'separate')]
    assert 'HDR sky emission draws=' in direct_log, direct_log[-1000:]
    if separate != frame:
        changed = [(x, y, p, q) for y, (a, b) in enumerate(zip(separate, frame))
                   for x, (p, q) in enumerate(zip(a, b)) if p != q]
        raise AssertionError(f'{mode} direct and indirect differ at {len(changed)} pixels, first {changed[0]}')
    bound, _ = results[(mode, 'bound')]
    assert bound == frame, f'{mode} differs between bound and indexed samplers'
    assert frame[SKY_ROWS:] == reference[SKY_ROWS:], 'excess must not cross the depth silhouette'
    assert all(a[W//2:] == b[W//2:] for a, b in zip(frame, reference)), 'other record in indirect batch changed'
    assert all(p[3] == q[3] for a, b in zip(frame, reference) for p, q in zip(a, b)), 'alpha changed'
    hot = sum(any(p[k] > q[k] + 3 for k in range(3)) for a, b in zip(frame, reference) for p, q in zip(a, b))
    print(f'{mode} HDR emitter pixels {hot}, reference {reference[10][10]}, emitted {frame[10][10]}')
    assert hot >= W * SKY_ROWS // 4, (mode, hot, log[-1000:])
    if mode == 'fade':
        for label in ('dyn_indirect', 'dyn_direct'):
            baked, baked_log = results[(mode, label)]
            assert 'key=1/0/op3/' in baked_log and 'HDR sky emission draws=' in baked_log, baked_log[-1800:]
            assert baked == frame, 'dynamic depth state changed stellar emission'
        for front in ('cloud', 'star'):
            lit, _ = results[(mode, f'stack_{front}_lit')]
            base, _ = results[(mode, f'stack_{front}_base')]
            if front == 'cloud':
                assert lit == base, 'an opaque foreground cloud leaked hidden starlight'
            else:
                assert lit[10][10][0] > base[10][10][0] + 3, 'a background cloud obscured a nearer star'
    masked, _ = results[(mode, 'masked')]
    native_masked, _ = results[(mode, 'native_masked')]
    assert masked == native_masked and masked != frame, 'a discarded fragment emitted light'

vk_validation.check_logs(validation_logs)
