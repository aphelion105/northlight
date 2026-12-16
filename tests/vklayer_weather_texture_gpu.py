"""The screen-weather family's draw-time features in the layer's offscreen GPU fixture (src/vklayer/weather_textures.inl).

Both reuse the blob decal fixture (vklayer_blob_gpu.inl): the stock-material quad drawn twice, left half and right half. The
left draw samples bindless element 0 and is the control; the right draw's per-draw record points at element 1.
 - Rain blend: the pipeline's vertex shader is named `rain` and its blend is DST_COLOR*SRC_COLOR; the layer rewrites it to
   source alpha at pipeline creation. A quarter grey source then draws as 0.25, where the stock blend gives half the background.
 - Menu backdrop: see check_weather_textures' last block.
 - Rain mist: element 1 is an 8x32 B8G8R8A8 image whose hash NORTHLIGHT_TEST_MIST_HASH admits, and the pipeline is the
   mist's source-alpha blend. The first frame's rain draws (the `rain` vertex name) tell the second frame it rains; the
   mist draw is then skipped (right half shows the background) and the control draw is not."""
import os
from pathlib import Path
import subprocess

import build_vulkan_layer as layer
import northlight_paths as fp

W, H = 320, 180
LEFT, RIGHT = (120 * W + 80) * 4, (120 * W + 240) * 4
MIST = bytes((i * 7 + 3) & 255 for i in range(8 * 32 * 4))   # the fixture's mist upload (vklayer_blob_gpu.inl)
BACKDROP = bytes((i * 7 + 3) & 255 for i in range(16 * 16 * 4))   # the fixture's synthetic menu backdrop upload (16x16 B8G8R8A8)


def fnv1a64(data):
    h = 14695981039346656037
    for byte in data:
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def check_weather_textures(out, exe, runtime):
    out.mkdir(exist_ok=True)
    shaders = out / 'weather-texture-shaders'
    shaders.mkdir(exist_ok=True)
    tool = layer.glslang(None)
    for source, name in ((fp.TESTS / 'vklayer_wmo.vert', 'wmo.vert.spv'), (fp.TESTS / 'vklayer_blob.frag', 'blob.frag.spv'),
                         (fp.TESTS / 'vklayer_rain_blend.frag', 'rain_blend.frag.spv')):
        subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / name), str(source)],
                       check=True, capture_output=True)
    settings_root = out / 'weather-texture-settings-root'
    settings_root.mkdir(exist_ok=True)
    log_path = Path(runtime) / 'northlight-vklayer.log'

    def render(name, *, shader, raining, family, blend='mist', path='record', opaque=False, quality=(), backdrop=None, full=True,
               menu_backdrop=None, menu_climate=None, full_image=False):
        # `rain` names the vertex shader a Weather-class pipeline, so its draws count as native rain. A menu backdrop's draws are
        # the model class ("Diffuse_T1").
        shaderName = 'rain' if raining else 'Diffuse_T1' if (backdrop or menu_backdrop) else 'MapObjDiffuse_T1'
        (shaders / 'manifest.txt').write_text('record 10000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\n'
                                              f'name {shaderName}:0\n', encoding='ascii')
        image = out / f'weather-{blend}-{path}-{name}.bgra'
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(shaders),
                   NORTHLIGHT_VKLAYER_MARKER='3', NORTHLIGHT_TEST_BLOB_DECAL=shader, NORTHLIGHT_TEST_BLOB_DECAL_PATH=path,
                   NORTHLIGHT_TEST_SETTINGS_ROOT=str(settings_root), NORTHLIGHT_TEST_BLOOM='0',
                   NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE='none', NORTHLIGHT_TEST_REGIONAL_APPEARANCE='0',
                   NORTHLIGHT_TEST_REGIONAL_FOG='0')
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
        if family:
            env['NORTHLIGHT_VKLAYER_EVIDENCE'] = 'ScreenWeather'
        keys = {'AOStrength': 0, 'HorizonHaze': 0, 'NightBrightness': 0, 'WorldFog': 0, 'FogClouds': 0, 'LocalLights': 0, 'GI': 0,
                'SkyClouds': 0, 'AuroraStrength': 0, 'CelestialEffects': 0, 'SpellFog': 0, 'WorldShadows': 0, 'ShadowStrength': 0,
                'AutoCavity': 0, 'RainLens': 0, 'SnowLens': 0, 'SnowFrost': 0, 'SandLens': 0}
        keys.update(quality)
        (settings_root / 'northlight-quality.ini').write_text('[Quality]\n' + ''.join(f'{k}={v}\n' for k, v in keys.items()),
                                                              encoding='ascii')
        run = subprocess.run([str(exe), str(image), str(shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert run.returncode == 0, (name, run.stdout, run.stderr)
        log = log_path.read_text(encoding='utf-8', errors='replace')
        (out / f'weather-{blend}-{path}-{name}.log').write_text(log, encoding='utf-8')
        assert 'LAYER VK_LAYER_NORTHLIGHT loaded' in log, log[:400]
        data = image.read_bytes()
        assert len(data) == W * H * 4
        if full_image:
            return data, log
        return data[LEFT:LEFT + 3], data[RIGHT:RIGHT + 3], log

    result = {}

    # Rain blend: a running feature, so no evidence family. The default RainLens=1 keeps worldRainBlendEnabled() true while the
    # lens strength 0 keeps its particles off the sampled pixels.
    left, right, log = render('rain', shader='rain_blend.frag.spv', raining=True, family=False, blend='rain',
                              quality={'RainLens': 1, 'RainLensStrength': 0})
    assert 'RAINBLEND' in log, log[-1500:]
    assert all(abs(c - 64) <= 2 for c in left + right), f'rain streaks did not blend with source alpha: {left!r} {right!r}'
    result['rain_blend'] = left[0]
    print(f'rain blend: source-alpha result {left[0]} (a 0.25 source)')

    for path in ('record', 'inline'):   # the per-draw record (bindless set 2) and the client's own set 0
        base = dict(shader='blob.frag.spv', raining=True, family=True, path=path)
        drawn, hidden, log = render('rain', **base)
        assert 'MISTSKIP hiding rain mist' in log, log[-1500:]
        assert drawn == bytes(3), f'{path}: the control draw changed: {drawn!r}'
        background = hidden[0]
        assert background > 40 and hidden == bytes([background]) * 3, f'{path}: the mist was not hidden: {hidden!r}'
        cases = {   # name: render arguments -> the right half is drawn (black)
            'dry': dict(base, raining=False),
            'no-family': dict(base, family=False),
            'weather-off': dict(base, quality={'Weather': 0}),
        }
        if path == 'inline':
            cases['opaque'] = dict(base, opaque=True)   # an opaque draw that binds the same set is not mist
        for name, arguments in cases.items():
            left, right, log = render(name, **arguments)
            assert left == bytes(3) and right == bytes(3), (path, name, left, right)
            assert 'MISTSKIP hiding' not in log, (path, name)
            if name == 'opaque':
                assert 'is not a SrcAlpha/InvSrcAlpha blend' in log, log[-1500:]   # a hit on the wrong blend is only logged
        print(f'rain mist ({path}): hidden while raining (background {background}); drawn when dry, without the family, with Weather=0'
              + (', opaque' if path == 'inline' else ''))
        result[path] = {'background': background}

    # Menu backdrop recognition (menu_backdrop.inl) and precipitation (menu_weather.inl). A glue frame whose full-viewport
    # Model draw has a projection and lighting in its rows and samples the synthetic upload is a proven backdrop ("Menu:ui_dwarf",
    # a snow climate) and draws precipitation; half-viewport or unlit rows leave it unproven (no change).
    def diff_pixels(a, b):
        return sum(1 for i in range(0, len(a), 4) if a[i:i + 3] != b[i:i + 3])

    base = dict(shader='blob.frag.spv', raining=False, family=True, backdrop='lit', full_image=True)
    proven_img, log = render('backdrop', **base)
    assert 'MENUBACKDROP proven scene=Menu:ui_dwarf' in log and 'climate=snow' in log, log[-1500:]
    assert 'MENUBACKDROP not a backdrop' not in log, log[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow' in log, log[-1500:]
    cases = {   # name: render arguments, the reason expected instead of a proof
        'half-viewport': (dict(base, full=False), 'no full-viewport model draw'),
        'unlit': (dict(base, backdrop='unlit'), 'no lighting proof'),
    }
    for name, (arguments, expected) in cases.items():
        img, log = render(f'backdrop-{name}', **arguments)
        assert f'MENUBACKDROP not a backdrop: {expected}' in log and 'MENUBACKDROP proven' not in log, (name, log[-1500:])
        assert 'MENUWEATHER active' not in log, (name, log[-1500:])
        if name == 'unlit':
            assert diff_pixels(proven_img, img) > 0, 'proven backdrop did not draw precipitation over unproven frame'
    for name, arguments in {'no-family': dict(base, family=False), 'weather-off': dict(base, quality={'Weather': 0})}.items():
        _, log = render(f'backdrop-{name}', **arguments)
        assert 'MENUBACKDROP' not in log and 'MENUWEATHER' not in log, (name, log[-1500:])
    print('menu backdrop: proven with a full-viewport model draw, rows and a backdrop texture; not with a half viewport, '
          'a failed lighting proof, without the family or with Weather=0')

    # Menu precipitation sizing (RainDropSize / SnowFlakeSize) and climate selection via NORTHLIGHT_TEST_MENU_BACKDROP.
    menu_base = dict(shader='blob.frag.spv', raining=False, family=True, blend='menu', menu_backdrop='ui_dwarf', full_image=True)
    rain100, log_r100 = render('rain-100', **menu_base, menu_climate='rain', quality={'RainDropSize': 100})
    rain300, log_r300 = render('rain-300', **menu_base, menu_climate='rain', quality={'RainDropSize': 300})
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=rain variant=quality size=1.00' in log_r100, log_r100[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=rain variant=quality size=3.00' in log_r300, log_r300[-1500:]
    rain_diff = diff_pixels(rain100, rain300)
    assert rain_diff > 0, 'RainDropSize=300 did not change menu rain precipitation pixels'

    snow100, log_s100 = render('snow-100', **menu_base, menu_climate='snow', quality={'SnowFlakeSize': 100})
    snow300, log_s300 = render('snow-300', **menu_base, menu_climate='snow', quality={'SnowFlakeSize': 300})
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow variant=quality size=1.00' in log_s100, log_s100[-1500:]
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow variant=quality size=3.00' in log_s300, log_s300[-1500:]
    snow_diff = diff_pixels(snow100, snow300)
    assert snow_diff > 0, 'SnowFlakeSize=300 did not change menu snow precipitation pixels'
    assert diff_pixels(rain100, snow100) > 0, 'snow climate did not differ from rain climate'

    # Backdrop snow lens: on a proven glue frame with the snow climate, SnowLens=1 changes pixels vs SnowLens=0.
    lens_on, log_lens = render('snow-lens-on', **menu_base, menu_climate='snow',
                               quality={'SnowFlakeSize': 100, 'SnowLens': 1, 'SnowLensStrength': 100,
                                        'SnowFrost': 1, 'SnowFrostStrength': 100})
    lens_diff = diff_pixels(snow100, lens_on)
    assert lens_diff > 0, 'backdrop snow lens did not change pixels against SnowLens=0'
    assert ('SNOWLENS active' in log_lens or 'FROST active' in log_lens), log_lens[-1500:]
    print(f'menu weather: rain size diff={rain_diff} px, snow size diff={snow_diff} px, snow lens diff={lens_diff} px')
    result['menu_weather'] = {'rain_size_diff': rain_diff, 'snow_size_diff': snow_diff, 'snow_lens_diff': lens_diff}
    return result
