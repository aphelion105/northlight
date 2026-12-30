"""The screen-weather family's draw-time features in the layer's offscreen GPU fixture (src/vklayer/weather_textures.inl).

Both reuse the blob decal fixture (vklayer_blob_gpu.inl): the stock-material quad drawn twice, left half and right half. The
left draw samples bindless element 0 and is the control; the right draw's per-draw record points at element 1.
 - Rain blend: the pipeline's vertex shader is named `rain` and its blend is DST_COLOR*SRC_COLOR; the layer rewrites it to
   source alpha at pipeline creation. A quarter grey source then draws as 0.25, where the stock blend gives half the background.
 - Menu backdrop: see check_weather_textures' last block.
 - Rain mist: element 1 is an 8x32 B8G8R8A8 image whose hash NORTHLIGHT_TEST_MIST_HASH admits, and the pipeline is the
   mist's source-alpha blend. The first frame's rain draws (the `rain` vertex name) tell the second frame it rains; the
   mist draw is then skipped (right half shows the background) and the control draw is not."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
from shutil import copyfile
import subprocess

import build_vulkan_layer as layer
import northlight_paths as fp
import vk_validation

W, H = 320, 180
LEFT, RIGHT = (120 * W + 80) * 4, (120 * W + 240) * 4
MIST = bytes((i * 7 + 3) & 255 for i in range(8 * 32 * 4))   # the fixture's mist upload (vklayer_blob_gpu.inl)
BACKDROP = bytes((i * 7 + 3) & 255 for i in range(16 * 16 * 4))   # the fixture's synthetic menu backdrop upload (16x16 B8G8R8A8)


def fnv1a64(data):
    h = 14695981039346656037
    for byte in data:
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def check_weather_textures(out, exe, runtime, *, validation_logs, dynamic_depth=False):
    out.mkdir(exist_ok=True)
    shaders = out / 'weather-texture-shaders'
    shaders.mkdir(exist_ok=True)
    tool = layer.glslang(None)
    compile_jobs = ((fp.TESTS / 'vklayer_wmo.vert', 'wmo.vert.spv'), (fp.TESTS / 'vklayer_blob.frag', 'blob.frag.spv'),
                    (fp.TESTS / 'vklayer_rain_blend.frag', 'rain_blend.frag.spv'))
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        list(pool.map(lambda job: subprocess.run(
            [str(tool), '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / job[1]), str(job[0])],
            check=True, capture_output=True), compile_jobs))
    shader_dirs = {}
    for shaderName in ('rain', 'Diffuse_T1', 'MapObjDiffuse_T1'):
        sdir = shaders / shaderName
        sdir.mkdir(exist_ok=True)
        for _, spv_name in compile_jobs:
            copyfile(shaders / spv_name, sdir / spv_name)
        (sdir / 'manifest.txt').write_text('record 10000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\n'
                                           f'name {shaderName}:0\n', encoding='ascii')
        shader_dirs[shaderName] = sdir
    rig = shaders / 'backdrop-geometry'
    rig.mkdir(exist_ok=True)
    copyfile(shaders / 'blob.frag.spv', rig / 'blob.frag.spv')
    copyfile(shader_dirs['Diffuse_T1'] / 'manifest.txt', rig / 'manifest.txt')
    subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '-o', str(rig / 'wmo.vert.spv'),
                    str(fp.TESTS / 'vklayer_menu_pose.vert')], check=True, capture_output=True)
    settings_root = out / 'weather-texture-settings-root'
    settings_root.mkdir(exist_ok=True)

    def render(name, *, shader, raining, family, blend='mist', path='record', opaque=False, quality=(), backdrop=None, full=True,
               menu_backdrop=None, menu_climate=None, full_image=False, upload_reads=False):
        # `rain` names the vertex shader a Weather-class pipeline, so its draws count as native rain. A menu backdrop's draws are
        # the model class ("Diffuse_T1").
        shaderName = 'rain' if raining else 'Diffuse_T1' if (backdrop or menu_backdrop) else 'MapObjDiffuse_T1'
        active_shaders = rig if backdrop == 'pose' else shader_dirs[shaderName]
        image = out / f'weather-{blend}-{path}-{name}.bgra'
        call_settings = settings_root / f'{blend}-{path}-{name}'
        call_settings.mkdir(exist_ok=True)
        log_path = out / f'weather-{blend}-{path}-{name}.log'
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(active_shaders),
                   NORTHLIGHT_VKLAYER_MARKER='3', NORTHLIGHT_TEST_BLOB_DECAL=shader, NORTHLIGHT_TEST_BLOB_DECAL_PATH=path,
                   NORTHLIGHT_TEST_SETTINGS_ROOT=str(call_settings), NORTHLIGHT_TEST_LOG_PATH=str(log_path),
                   NORTHLIGHT_TEST_BLOOM='0', NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE='none',
                   NORTHLIGHT_TEST_REGIONAL_APPEARANCE='0', NORTHLIGHT_TEST_REGIONAL_FOG='0')
        if backdrop == 'pose':
            env['NORTHLIGHT_TEST_BACKDROP_GEOMETRY'] = '1'
            if quality.get('GI'):
                env.update(NORTHLIGHT_TEST_EXTRA_FRAMES='2', NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS='10',
                           NORTHLIGHT_TEST_WAIT_LOG='MENULIGHTING active scene=Menu:ui_dwarf sky=1 shadows=1 gi=1')
        if dynamic_depth:
            env['NORTHLIGHT_TEST_DYNAMIC_DEPTH'] = '1'
        if menu_backdrop:
            env['NORTHLIGHT_TEST_MENU_BACKDROP'] = menu_backdrop
            if menu_climate:
                env['NORTHLIGHT_TEST_MENU_CLIMATE'] = menu_climate
        elif backdrop:
            env.update(NORTHLIGHT_TEST_BACKDROP_TEXTURE='1', NORTHLIGHT_TEST_BACKDROP_HASH='%x' % fnv1a64(BACKDROP),
                       NORTHLIGHT_TEST_BACKDROP_ROWS=backdrop)
            if full:
                env['NORTHLIGHT_TEST_BACKDROP_FULL'] = '1'
        elif blend == 'mist':
            env.update(NORTHLIGHT_TEST_MIST_TEXTURE='1', NORTHLIGHT_TEST_MIST_HASH='%x' % fnv1a64(MIST))
            if opaque:
                env['NORTHLIGHT_TEST_MIST_OPAQUE'] = '1'
        else:
            env['NORTHLIGHT_TEST_RAIN_BLEND'] = '1'
        if upload_reads:
            env['NORTHLIGHT_TEST_UPLOAD_READS'] = '1'
            env['NORTHLIGHT_VKLAYER_EVIDENCE'] = 'Tideglass'
        if family:
            env['NORTHLIGHT_VKLAYER_EVIDENCE'] = 'ScreenWeather'
        keys = {'AOStrength': 0, 'HorizonHaze': 0, 'NightBrightness': 0, 'WorldFog': 0, 'FogClouds': 0, 'LocalLights': 0, 'GI': 0,
                'SkyClouds': 0, 'AuroraStrength': 0, 'CelestialEffects': 0, 'SpellFog': 0, 'WorldShadows': 0, 'ShadowStrength': 0,
                'AutoCavity': 0, 'RainLens': 0, 'SnowLens': 0, 'SnowFrost': 0, 'SandLens': 0}
        keys.update(quality)
        (call_settings / 'northlight-quality.ini').write_text('[Quality]\n' + ''.join(f'{k}={v}\n' for k, v in keys.items()),
                                                              encoding='ascii')
        vk_validation.from_knob(env, logs=validation_logs)
        run = subprocess.run([str(exe), str(image), str(active_shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert run.returncode == 0, (name, run.stdout, run.stderr)
        if upload_reads:
            for what, size in (('upload', len(MIST)), ('rain', 42 * 24)):
                counts = re.findall(rf'{what} reads=(\d+) blocked=(\d+) last=(\d+)', run.stdout)
                assert any(int(reads) for reads, _, _ in counts), (f'the layer did not read the {what} data', run.stdout)
                assert all(blocked == '0' for _, blocked, _ in counts), (f'a read of the {what} data blocked the creation of an image view', counts)
                assert max(int(last) for _, _, last in counts) >= size - 64, (f'the layer read only part of the {what} data', counts)
        log = log_path.read_text(encoding='utf-8', errors='replace')
        assert 'LAYER VK_LAYER_NORTHLIGHT loaded' in log, log[:400]
        data = image.read_bytes()
        assert len(data) == W * H * 4
        if full_image:
            return data, log
        return data[LEFT:LEFT + 3], data[RIGHT:RIGHT + 3], log

    backdrop_base = dict(shader='blob.frag.spv', raining=False, family=False, backdrop='lit', full_image=True)
    menu_base = dict(shader='blob.frag.spv', raining=False, family=True, blend='menu', menu_backdrop='ui_dwarf', full_image=True)
    jobs = [
        ('rain_blend', 'rain', dict(shader='rain_blend.frag.spv', raining=True, family=False, blend='rain',
                                    quality={'Weather': 1, 'RainLens': 0})),
        ('backdrop', 'backdrop', backdrop_base),
        ('backdrop-half-viewport', 'backdrop-half-viewport', dict(backdrop_base, full=False)),
        ('backdrop-unlit', 'backdrop-unlit', dict(backdrop_base, backdrop='unlit')),
        ('backdrop-weather-off', 'backdrop-weather-off', dict(backdrop_base, quality={'Weather': 0})),
        ('pose-off', 'pose-off', dict(backdrop_base, backdrop='pose', quality={'Weather': 0})),
        ('pose-on', 'pose-on', dict(backdrop_base, backdrop='pose', quality={
            'Weather': 0, 'WorldShadows': 1, 'ShadowStrength': 90, 'GI': 1, 'GIStrength': 80, 'GIRays': 8,
            'GIDistance': 32, 'CelestialEffects': 1, 'AOStrength': 80, 'WorldFog': 1})),
        ('rain-100', 'rain-100', dict(menu_base, menu_climate='rain', quality={'RainDropSize': 100})),
        ('rain-300', 'rain-300', dict(menu_base, menu_climate='rain', quality={'RainDropSize': 300})),
        ('snow-100', 'snow-100', dict(menu_base, menu_climate='snow', quality={'SnowFlakeSize': 100})),
        ('snow-300', 'snow-300', dict(menu_base, menu_climate='snow', quality={'SnowFlakeSize': 300})),
        ('snow-lens-on', 'snow-lens-on', dict(menu_base, menu_climate='snow',
                                              quality={'SnowFlakeSize': 100, 'SnowLens': 1, 'SnowLensStrength': 100,
                                                       'SnowFrost': 1, 'SnowFrostStrength': 100})),
    ]
    for path in ('record', 'inline'):
        base = dict(shader='blob.frag.spv', raining=True, family=False, path=path)
        jobs += [
            ((path, 'rain'), 'rain', base),
            ((path, 'dry'), 'dry', dict(base, raining=False)),
            ((path, 'rain-upload-reads'), 'rain-upload-reads', dict(base, upload_reads=True)),
            ((path, 'weather-off'), 'weather-off', dict(base, quality={'Weather': 0})),
        ]
        if path == 'inline':
            jobs.append(((path, 'opaque'), 'opaque', dict(base, opaque=True)))

    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        results = dict(zip((k for k, _, _ in jobs), pool.map(lambda j: render(j[1], **j[2]), jobs)))

    result = {}

    # Rain blend: runs on Weather=1 (with Effects=1) even when Contact AO, Horizon Haze and RainLens are all off.
    left, right, log = results['rain_blend']
    assert 'RAINBLEND' in log, log[-1500:]
    assert all(abs(c - 64) <= 2 for c in left + right), f'rain streaks did not blend with source alpha: {left!r} {right!r}'
    result['rain_blend'] = left[0]
    print(f'rain blend: source-alpha result {left[0]} (a 0.25 source)')

    for path in ('record', 'inline'):   # the per-draw record (bindless set 2) and the client's own set 0
        assert results[(path, 'rain-upload-reads')][:2] == results[(path, 'rain')][:2], f'{path}: the trapped upload changed the picture'
        drawn, hidden, log = results[(path, 'rain')]
        assert 'MISTSKIP hiding rain mist' in log, log[-1500:]
        assert drawn == bytes(3), f'{path}: the control draw changed: {drawn!r}'
        background = hidden[0]
        assert background > 40 and hidden == bytes([background]) * 3, f'{path}: the mist was not hidden: {hidden!r}'
        names = ('dry', 'weather-off', 'opaque') if path == 'inline' else ('dry', 'weather-off')
        for name in names:
            left, right, log = results[(path, name)]
            assert left == bytes(3) and right == bytes(3), (path, name, left, right)
            assert 'MISTSKIP hiding' not in log, (path, name)
            if name == 'opaque':
                assert 'is not a SrcAlpha/InvSrcAlpha blend' in log, log[-1500:]   # a hit on the wrong blend is only logged
        print(f'rain mist ({path}): hidden while raining without evidence (background {background}); drawn when dry or with Weather=0'
              + (', opaque' if path == 'inline' else ''))
        result[path] = {'background': background}

    # Menu backdrop recognition (menu_backdrop.inl) and precipitation (menu_weather.inl). A glue frame whose full-viewport
    # Model draw has a projection and lighting in its rows and samples the synthetic upload is a proven backdrop ("Menu:ui_dwarf",
    # a snow climate) and draws precipitation; half-viewport or unlit rows leave it unproven (no change).
    def diff_pixels(a, b):
        return sum(1 for i in range(0, len(a), 4) if a[i:i + 3] != b[i:i + 3])

    proven_img, log = results['backdrop']
    assert 'MENUBACKDROP proven scene=Menu:ui_dwarf' in log and 'climate=snow' in log, log[-1500:]
    assert 'MENUBACKDROP not a backdrop' not in log, log[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow' in log, log[-1500:]
    for name, expected in (('half-viewport', 'no full-viewport model draw'), ('unlit', 'no lighting proof')):
        img, log = results[f'backdrop-{name}']
        assert f'MENUBACKDROP not a backdrop: {expected}' in log and 'MENUBACKDROP proven' not in log, (name, log[-1500:])
        assert 'MENUWEATHER active' not in log, (name, log[-1500:])
        if name == 'unlit':
            assert diff_pixels(proven_img, img) > 0, 'proven backdrop did not draw precipitation over unproven frame'
    _, log = results['backdrop-weather-off']
    assert 'MENUBACKDROP' not in log and 'MENUWEATHER' not in log, ('weather-off', log[-1500:])
    print('menu backdrop: proven without evidence with a full-viewport model draw, rows and a backdrop texture; '
          'not with a half viewport, a failed lighting proof, or with Weather=0')

    dark, off_log = results['pose-off']
    lit, pose_log = results['pose-on']
    assert 'MENULIGHTING active' not in off_log and 'MENUWEATHER active' not in pose_log
    assert 'MENULIGHTING active scene=Menu:ui_dwarf sky=1 shadows=1 gi=1 ao=1' in pose_log, pose_log[-1900:]
    lit_pixels = diff_pixels(lit, dark)
    assert lit_pixels > 100, 'lighting without weather did not affect the scene'
    print(f'menu lighting: captured pose, sky, shadows, probes and contact AO, {lit_pixels} changed pixels without snow')

    # Menu precipitation sizing (RainDropSize / SnowFlakeSize) and climate selection via NORTHLIGHT_TEST_MENU_BACKDROP.
    rain100, log_r100 = results['rain-100']
    rain300, log_r300 = results['rain-300']
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=rain variant=quality size=1.00' in log_r100, log_r100[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=rain variant=quality size=3.00' in log_r300, log_r300[-1500:]
    rain_diff = diff_pixels(rain100, rain300)
    assert rain_diff > 0, 'RainDropSize=300 did not change menu rain precipitation pixels'

    snow100, log_s100 = results['snow-100']
    snow300, log_s300 = results['snow-300']
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow variant=quality size=1.00' in log_s100, log_s100[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow variant=quality size=3.00' in log_s300, log_s300[-1500:]
    snow_diff = diff_pixels(snow100, snow300)
    assert snow_diff > 0, 'SnowFlakeSize=300 did not change menu snow precipitation pixels'
    assert diff_pixels(rain100, snow100) > 0, 'snow climate did not differ from rain climate'

    # Backdrop snow lens: on a proven glue frame with the snow climate, SnowLens=1 changes pixels vs SnowLens=0.
    lens_on, log_lens = results['snow-lens-on']
    lens_diff = diff_pixels(snow100, lens_on)
    assert lens_diff > 0, 'backdrop snow lens did not change pixels against SnowLens=0'
    assert ('SNOWLENS active' in log_lens or 'FROST active' in log_lens), log_lens[-1500:]
    print(f'menu weather: rain size diff={rain_diff} px, snow size diff={snow_diff} px, snow lens diff={lens_diff} px')
    result['menu_weather'] = {'rain_size_diff': rain_diff, 'snow_size_diff': snow_diff, 'snow_lens_diff': lens_diff}
    return result
