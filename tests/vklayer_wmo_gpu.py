"""Exercise the stock WMO material variant in the layer's offscreen GPU fixture."""
from hashlib import sha256
import os
from shutil import copyfile
import subprocess

import build_vulkan_layer as layer
import northlight_paths as fp


def check_wmo_cavity(out, exe, runtime, stock=None, *, shadowed=False):
    out.mkdir(exist_ok=True)
    stock_index = 3 if shadowed else 0
    variant = ['-DNORTHLIGHT_STOCK_WMO_SHADOWED=1'] if shadowed else []
    shaders = out / 'wmo-shaders'
    shaders.mkdir(exist_ok=True)
    tool = layer.glslang(None)
    diffuse = fp.SRC / 'vklayer' / 'stock_wmo_diffuse.frag'
    for source, name, extra in ((fp.TESTS / 'vklayer_wmo.vert', 'wmo.vert.spv', []),
                                (diffuse, 'wmo-stock.spv', variant), (diffuse, 'wmo-other.spv', [*variant, '-g'])):
        subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', *extra, '-o', str(shaders / name), str(source)],
                       check=True, capture_output=True)
    if stock is not None:
        copyfile(stock, shaders / 'wmo-stock.spv')
    (shaders / 'manifest.txt').write_text(
        'record 10000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\nname MapObjDiffuse_T1:0\n'
        f'record 20000000000000000000000000000000 pixel ps_3_0 wmo-stock.spv\nname MapObjDiffuse:{stock_index}\n'
        f'record 30000000000000000000000000000000 pixel ps_3_0 wmo-other.spv\nname MapObjDiffuse:{stock_index}\n', encoding='ascii')

    profile_runtime = out / 'wmo-profile-layer'
    profile_runtime.mkdir(exist_ok=True)
    for binary in ('VkLayer_northlight.dll', 'VkLayer_northlight.json'):
        copyfile(runtime / binary, profile_runtime / binary)
    (profile_runtime / 'ao.ini').write_text(
        'wmocavity = 1\nstrength = 0\nhaze = 0\nbloom = 0\nnightbrightness = 0\nworldfog = 0\n'
        'regionalfog = 0\nfogclouds = 0\nlive = 0\n', encoding='ascii')

    def render(enabled, original=True, profile=False, blended=False):
        control = 'profile' if enabled is None else str(int(enabled))
        name = f'wmo-{"blend" if blended else "profile" if profile else "stock" if original else "other"}-{control}'
        active_runtime = profile_runtime if profile else runtime
        image = out / (name + '.bgra')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(active_runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(shaders),
                   NORTHLIGHT_VKLAYER_MARKER='3' if profile else '0',
                   NORTHLIGHT_TEST_WMO_CAVITY='wmo-stock.spv' if original else 'wmo-other.spv')
        if enabled is not None:
            env['NORTHLIGHT_VKLAYER_WMO_CAVITY'] = str(int(enabled))
        if blended:
            env['NORTHLIGHT_TEST_WMO_BLEND'] = '1'
        run = subprocess.run([str(exe), str(image), str(shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert run.returncode == 0, (name, run.stdout, run.stderr)
        log = (active_runtime / 'northlight-vklayer.log').read_text(encoding='utf-8', errors='replace')
        (out / (name + '.log')).write_text(log, encoding='utf-8')
        assert 'LAYER VK_LAYER_NORTHLIGHT loaded' in log, log[:400]
        expect_active = not blended and original and (profile if enabled is None else enabled)
        assert (f'WMOCAVITY active shader=MapObjDiffuse:{stock_index}' in log) == expect_active, log[-1500:]
        assert 'WMOCAVITY pipeline fallback' not in log, log[-1500:]
        data = image.read_bytes()
        assert len(data) == 320 * 180 * 4
        return data, run.stdout.splitlines()[0]

    baseline, device = render(False)
    detailed, _ = render(True)
    assert detailed == render(None, profile=True)[0], 'the startup profile differed from the explicit enable switch'
    assert baseline == render(False, profile=True)[0], 'the explicit disable switch did not override the startup profile'
    unsupported, _ = render(False, original=False)
    assert unsupported == render(True, original=False)[0], 'the layer changed an unrecognized shader'
    assert baseline == unsupported, 'the rewritten stock combiner changed the baseline image'
    if shadowed:
        blended, _ = render(False, blended=True)
        assert baseline != blended, 'the blended fixture needs separate output'
        assert blended == render(True, blended=True)[0], 'the layer changed a blended pipeline'
    assert baseline[3::4] == detailed[3::4], 'WMO relief changed stock alpha or discard coverage'
    assert detailed[:320*32*4] == bytes([255]) * (320*32*4), 'the alpha-test fixture no longer discards low alpha'
    assert 170 <= detailed[320*120*4+3] <= 175, 'the WMO fragment alpha was not written'
    changed = [0, 0]
    cascades = [[0, 0, 0], [0, 0, 0]]
    for pixel, offset in enumerate(range(0, len(baseline), 4)):
        before, after = baseline[offset:offset+3], detailed[offset:offset+3]
        if before != after:
            assert all(a <= b for a, b in zip(after, before)), (pixel, before, after)
            side = (pixel % 320) // 160
            changed[side] += 1
            x = pixel % 160
            cascades[side][0 if x < 80 else 1 if x < 138 else 2] += 1
    assert min(changed) > 100, changed
    if shadowed:
        assert all(min(counts) > 0 for counts in cascades), cascades
    print(f'WMO material cavity MapObjDiffuse:{stock_index}: {device}; '
          f'{changed[0]} inline and {changed[1]} bindless pixels darkened')
    return {'device': device, 'inline_pixels_darkened': changed[0], 'bindless_pixels_darkened': changed[1],
            'shader': f'MapObjDiffuse:{stock_index}',
            'original_fragment_sha256': sha256((shaders / 'wmo-stock.spv').read_bytes()).hexdigest(),
            'stock_asset': stock is not None, 'alpha_equivalent': True, 'unsupported_shader_equivalent': True,
            'startup_profile_equivalent': True, 'environment_override_equivalent': True,
            **({'blended_pipeline_equivalent': True, 'darkened_pixels_by_distant_cascade': cascades} if shadowed else {})}
