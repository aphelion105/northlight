"""Exercise the stock WMO material variant in the layer's offscreen GPU fixture."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import os
import re
from shutil import copyfile
import subprocess

import build_vulkan_layer as layer
import northlight_paths as fp
import vk_validation
from vklayer_material_gpu import check_stock_materials
from vklayer_fixture_files import stage_boundary_shaders


def check_wmo_cavity(out, exe, runtime, stock=None, *, validation_logs, shadowed=False, dynamic_depth=False):
    out.mkdir(exist_ok=True)
    stock_index = 3 if shadowed else 0
    variant = ['-DNORTHLIGHT_STOCK_WMO_SHADOWED=1'] if shadowed else []
    shaders = out / 'wmo-shaders'
    shaders.mkdir(exist_ok=True)
    tool = layer.glslang(None)
    diffuse = fp.SRC / 'vklayer' / 'stock_wmo_diffuse.frag'
    compile_jobs = ((fp.TESTS / 'vklayer_wmo.vert', 'wmo.vert.spv', []),
                    (diffuse, 'wmo-stock.spv', variant), (diffuse, 'wmo-other.spv', [*variant, '-g']))
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        list(pool.map(lambda job: subprocess.run(
            [str(tool), '-V', '--target-env', 'vulkan1.2', *job[2], '-o', str(shaders / job[1]), str(job[0])],
            check=True, capture_output=True), compile_jobs))
    if stock is not None:
        copyfile(stock, shaders / 'wmo-stock.spv')
    (shaders / 'manifest.txt').write_text(
        'record 10000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\nname MapObjDiffuse_T1:0\n'
        f'record 20000000000000000000000000000000 pixel ps_3_0 wmo-stock.spv\nname MapObjDiffuse:{stock_index}\n'
        f'record 30000000000000000000000000000000 pixel ps_3_0 wmo-other.spv\nname MapObjDiffuse:{stock_index}\n', encoding='ascii')

    stage_boundary_shaders(exe, shaders)
    profile_runtime = out / 'wmo-profile-layer'
    profile_runtime.mkdir(exist_ok=True)
    for binary in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
        copyfile(runtime / binary, profile_runtime / binary)
    (profile_runtime / 'northlight.debug.ini').write_text('live = 0\n', encoding='ascii')
    settings_root = out / 'wmo-settings-root'
    settings_root.mkdir(exist_ok=True)

    def render(enabled, original=True, profile=False, blended=False, geometry=None, wall_mode=3, auto_bump=1):
        control = 'profile' if enabled is None else str(int(enabled))
        name = f'wmo-{"blend" if blended else "profile" if profile else "stock" if original else "other"}-{control}'
        if geometry is not None:
            name += f'-geometry-{geometry}-{wall_mode}-{auto_bump}'
        active_runtime = profile_runtime if profile else runtime
        image = out / (name + '.bgra')
        call_settings = settings_root / name
        call_settings.mkdir(exist_ok=True)
        log_path = out / (name + '.log')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(active_runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(shaders),
                   NORTHLIGHT_VKLAYER_MARKER='3',   # the mapped switch only applies with replay on (the old env override did not)
                   NORTHLIGHT_TEST_WMO_CAVITY='wmo-stock.spv' if original else 'wmo-other.spv',
                   NORTHLIGHT_TEST_LOG_PATH=str(log_path))
        # wmoCavity is a gated Materials feature: AutoCavity plus the evidence switch; the profile case keeps it on.
        (call_settings / 'northlight-quality.ini').write_text(
            '[Quality]\nAutoCavity=%d\nAOStrength=0\nHorizonHaze=0\nNightBrightness=0\nWorldFog=0\nFogClouds=0\n'
            'WorldShadows=0\nLocalLights=0\nGI=0\nSkyClouds=0\nAuroraStrength=0\nCelestialEffects=0\nSpellFog=0\n'
            % (1 if enabled is None else int(enabled)), encoding='ascii')
        env.update(NORTHLIGHT_TEST_SETTINGS_ROOT=str(call_settings), NORTHLIGHT_TEST_BLOOM='0',
                   NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE='none', NORTHLIGHT_TEST_REGIONAL_APPEARANCE='0',
                   NORTHLIGHT_VKLAYER_EVIDENCE='1')
        if geometry is not None:
            env.update(NORTHLIGHT_TEST_WMO_GEOMETRY='1', NORTHLIGHT_TEST_BACKDROP_ROWS='lit')
            with (call_settings / 'northlight-quality.ini').open('a', encoding='ascii') as ini:
                ini.write(f'AutoBump={auto_bump}\nAutoBumpWalls={wall_mode}\nAutoDisplacementStrength={geometry}\n')
        if blended:
            env['NORTHLIGHT_TEST_WMO_BLEND'] = '1'
        if dynamic_depth:
            env['NORTHLIGHT_TEST_DYNAMIC_DEPTH'] = '1'
        vk_validation.from_knob(env, logs=validation_logs)
        run = subprocess.run([str(exe), str(image), str(shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert run.returncode == 0, (name, run.stdout, run.stderr)
        log = log_path.read_text(encoding='utf-8', errors='replace')
        assert 'LAYER VK_LAYER_NORTHLIGHT loaded' in log, log[:400]
        expect_active = not blended and original and (profile if enabled is None else enabled)
        assert (f'WMOCAVITY active shader=MapObjDiffuse:{stock_index}' in log) == expect_active, log[-1500:]
        assert 'WMOCAVITY pipeline fallback' not in log, log[-1500:]
        if geometry is not None:
            expect_wall = bool(geometry and auto_bump and wall_mode == 3 and original and not blended)
            assert ('WMO displacement pipeline=' in log) == expect_wall, log[-1500:]
        data = image.read_bytes()
        assert len(data) == 320 * 180 * 4
        return data, run.stdout.splitlines()[0]

    if not shadowed and not dynamic_depth and stock is None:
        check_stock_materials(out, exe, runtime, validation_logs=validation_logs)
        flat = render(False, geometry=0)[0]
        raised = render(False, geometry=100)[0]
        assert flat != raised, 'WMO tessellation did not change the textured triangle'
        both = render(True, geometry=100)[0]
        assert both != raised, 'WMO tessellation suppressed cavity shading'
        assert both != render(True, geometry=0)[0], 'Cavity shading suppressed WMO tessellation'
        assert render(False, geometry=100, auto_bump=0)[0] == flat
        assert render(False, geometry=100, wall_mode=2)[0] == flat
        assert render(False, geometry=100, original=False)[0] == flat
        assert render(False, geometry=100, blended=True)[0] == render(False, geometry=0, blended=True)[0]
    jobs = [
        ('baseline', (False,), {}),
        ('detailed', (True,), {}),
        ('profile_on', (None,), {'profile': True}),
        ('profile_off', (False,), {'profile': True}),
        ('other_off', (False,), {'original': False}),
        ('other_on', (True,), {'original': False}),
    ]
    if shadowed:
        jobs += [
            ('blend_off', (False,), {'blended': True}),
            ('blend_on', (True,), {'blended': True}),
        ]
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        results = dict(zip((k for k, _, _ in jobs), pool.map(lambda j: render(*j[1], **j[2]), jobs)))

    baseline, device = results['baseline']
    detailed, _ = results['detailed']
    if dynamic_depth:
        log = (out / 'wmo-stock-1.log').read_text(encoding='utf-8')
        replaced = set(re.findall(r'WMOCAVITY pipeline=(\w+)', log))
        copies = [copy for game, copy in re.findall(r'DYNDEPTH clone P=(\w+) .* clone=(\w+)', log) if game in replaced]
        assert copies and replaced.issuperset(copies), 'the water split would draw the fixed-depth copy without the cavity'
    assert detailed == results['profile_on'][0], 'the startup profile differed from the explicit enable switch'
    assert baseline == results['profile_off'][0], 'the explicit disable switch did not override the startup profile'
    unsupported, _ = results['other_off']
    assert unsupported == results['other_on'][0], 'the layer changed an unrecognized shader'
    assert baseline == unsupported, 'the rewritten stock combiner changed the baseline image'
    if shadowed:
        blended, _ = results['blend_off']
        assert baseline != blended, 'the blended fixture needs separate output'
        assert blended == results['blend_on'][0], 'the layer changed a blended pipeline'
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
