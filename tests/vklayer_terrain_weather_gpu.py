"""Verify the stock terrain receiver with the original vertex and pixel SPIR-V."""
from hashlib import sha256
import os
from shutil import copyfile
import subprocess

import build_vulkan_layer as layer
import vk_validation
import northlight_paths as fp


def check_terrain_weather(out, exe, runtime, stock, *, validation_logs, auto_fixture=False, dynamic_depth=False):
    out.mkdir(exist_ok=True)
    shaders = out / 'terrain-shaders'
    shaders.mkdir(exist_ok=True)
    vertex = stock / 'vertex/dfeb898fa59331f705c36138dd916fc6.spv'
    pixel = stock / 'pixel/499822c6ab02ffa53caad4bfbd51cc32.spv'
    vertex_sha256, fragment_sha256 = (sha256(program.read_bytes()).hexdigest() for program in (vertex, pixel))
    assert vertex_sha256 == '9f46cbafe9694cfe8c17319983d02169f38592782edfd4a10ddae3bf9b608459'
    assert fragment_sha256 == '98e5a9c8e64f7c278bd09d2f2ebc74093a20808855593b20d6a0cb0baad2a22f'
    copyfile(vertex, shaders / 'terrain.vert.spv')
    copyfile(pixel, shaders / 'terrain-stock.frag.spv')
    alternate_vertex = vertex.read_bytes().replace(b'ReadVertexReg', b'TestVertexReg', 1)
    assert alternate_vertex != vertex.read_bytes(), 'expected an original debug symbol in the vertex program'
    (shaders / 'terrain-other.vert.spv').write_bytes(alternate_vertex)
    subprocess.run([str(layer.glslang(None)), '-V', '--target-env', 'vulkan1.2',
                    '-o', str(shaders / 'terrain-neutral.frag.spv'), str(fp.SRC / 'vklayer/stock_terrain_weather.frag')],
                   check=True, capture_output=True)
    (shaders / 'manifest.txt').write_text(
        'record dfeb898fa59331f705c36138dd916fc6 vertex vs_3_0 terrain.vert.spv\nname Terrain:25\n'
        'record a0000000000000000000000000000000 vertex vs_3_0 terrain-other.vert.spv\nname Terrain:25\n'
        'record 499822c6ab02ffa53caad4bfbd51cc32 pixel ps_3_0 terrain-stock.frag.spv\nname Terrain3:18\n'
        'record b0000000000000000000000000000000 pixel ps_3_0 terrain-neutral.frag.spv\nname Terrain3:18\n', encoding='ascii')

    profile_runtime = out / 'profile-layer'
    profile_runtime.mkdir(exist_ok=True)
    for binary in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
        copyfile(runtime / binary, profile_runtime / binary)

    def render(weather=None, control=None, profile=None, auto_sample=None, depth_dynamic=False, live_shadows=False):
        mode = weather if weather is not None else profile
        forced = mode in ('rain', 'snow')
        name = f'{weather or "default"}-{profile or "env"}-{control or "receiver"}'
        if auto_sample is not None:
            name += '-' + auto_sample
        active_runtime = runtime
        if profile is not None:
            active_runtime = profile_runtime
            (active_runtime / 'northlight.debug.ini').write_text('live = 0\n', encoding='ascii')
        image = out / (name + '.bgra')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(active_runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(shaders), NORTHLIGHT_VKLAYER_MARKER='0' if profile is None else '3',
                   NORTHLIGHT_TEST_TERRAIN_WEATHER='terrain-neutral.frag.spv' if control == 'neutral' else 'terrain-stock.frag.spv')
        vk_validation.from_knob(env, logs=validation_logs)
        settings_root = out / 'terrain-settings-root'
        settings_root.mkdir(exist_ok=True)
        (settings_root / 'northlight-quality.ini').write_text(
            '[Quality]\nAOStrength=0\nHorizonHaze=0\nNightBrightness=0\nWorldFog=0\nFogClouds=0\n'
            + ('DisableOriginalTerrainShadows=1\n' if live_shadows else ''), encoding='ascii')
        env.update(NORTHLIGHT_TEST_SETTINGS_ROOT=str(settings_root), NORTHLIGHT_TEST_BLOOM='0')
        if live_shadows:
            env['NORTHLIGHT_TEST_EXTRA_FRAMES'] = '1'
        if depth_dynamic:
            env['NORTHLIGHT_TEST_DYNAMIC_DEPTH'] = '1'
        if weather is not None:
            env['NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE'] = weather
        elif profile is not None:
            env['NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE'] = profile
            env['NORTHLIGHT_TEST_TERRAIN_WEATHER_TRACE'] = str(int(profile == 'auto'))
        if auto_sample is not None:
            env['NORTHLIGHT_TEST_TERRAIN_AUTO_SAMPLE'] = auto_sample
        if control == 'other-vertex':
            env['NORTHLIGHT_TEST_TERRAIN_VERTEX'] = 'terrain-other.vert.spv'
        if control == 'blended':
            env['NORTHLIGHT_TEST_WMO_BLEND'] = '1'
        if control in ('far', 'fog-zero', 'alpha-reject', 'light-off'):
            env['NORTHLIGHT_TEST_TERRAIN_' + control.upper().replace('-', '_')] = '1'
        if control == 'reusable':
            env['NORTHLIGHT_TEST_TERRAIN_REUSABLE'] = '1'
        result = subprocess.run([str(exe), str(image), str(shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert result.returncode == 0, (name, result.stdout, result.stderr)
        log = (active_runtime / 'northlight.vulkan.log').read_text(encoding='utf-8', errors='replace')
        (out / (name + '.log')).write_text(log, encoding='utf-8')
        expect = forced and control not in ('neutral', 'other-vertex', 'blended')
        assert f'TERRAINWEATHER startup mode={mode if forced or mode == "auto" else "none"}' in log, log[:1200]
        assert bool('TERRAINRAIN active' in log or 'TERRAINSNOW active' in log) == expect, log[-1200:]
        if auto_sample is not None:
            recording = auto_sample not in ('dry', 'closed') and control not in ('neutral', 'other-vertex', 'blended', 'reusable')
            assert ('TERRAINWEATHER_AUTO fixture recorded' in log) == recording, log[-1200:]
            wet = auto_sample in ('rain', 'snow', 'rain-observed', 'snow-observed')
            assert ('TERRAINWEATHER_AUTO active' in log) == (wet and recording), log[-1200:]
            assert ('TERRAINWEATHER_AUTO_LIVE primary=' in log) == (wet and recording), log[-1200:]
            if recording and auto_sample.endswith('-observed'):
                assert f'kind={auto_sample.removesuffix("-observed")} intensity=0.8000' in log, log[-1200:]
        elif mode == 'auto':
            assert 'TERRAINWEATHER_AUTO active' not in log, log[-1200:]
        assert 'pipeline fallback' not in log, log[-1200:]
        if depth_dynamic and live_shadows:
            assert 'DYNDEPTH fixture live terrain bind P=' in log and 'DYNDEPTH clone P=' in log, log[-3200:]
        data = image.read_bytes()
        assert len(data) == 320 * 180 * 4
        return data, result.stdout.splitlines()[0]

    if dynamic_depth:
        options = dict(profile='auto', auto_sample='rain', live_shadows=True)
        reference, _ = render(**options)
        candidate, _ = render(**options, depth_dynamic=True)
        assert candidate == reference, 'dynamic terrain changed the live shadow or weather substitution'
        return

    dry, device = render()
    assert any(value != 255 for value in dry), 'the stock receiver never reached the colour target'
    (neutral, _) = render(control='neutral')
    assert dry == neutral, 'stock and rewritten terrain combiner differ'
    brightened = {}
    modes = {}
    for weather in ('rain', 'snow'):
        wet, _ = render(weather)
        assert wet == render(profile=weather)[0], f'{weather} profile differs from its explicit override'
        modes[weather] = wet
        assert wet[3::4] == dry[3::4], 'weather changed stock terrain alpha'
        changed = [0, 0]
        for pixel_index, offset in enumerate(range(0, len(wet), 4)):
            before, after = dry[offset:offset+3], wet[offset:offset+3]
            if before != after:
                assert all(a >= b for a, b in zip(after, before)), (pixel_index, before, after)
                changed[(pixel_index % 320) // 160] += 1
        assert min(changed) > 100, changed
        brightened[weather] = changed
    assert modes['rain'] != modes['snow']
    assert render('none', profile='rain')[0] == dry, 'the explicit disable switch did not override the profile'
    assert render(profile='none')[0] == render(profile='invalid')[0] == dry
    assert render(profile='auto')[0] == dry, 'auto changed an unverified process image'
    assert render('rain', 'neutral')[0] == dry
    assert render('rain', 'other-vertex')[0] == dry
    for control in ('far', 'fog-zero', 'alpha-reject', 'blended', 'light-off'):
        assert render('rain', control)[0] == render(control=control)[0], control
    assert (out / 'default-env-alpha-reject.bgra').read_bytes() == bytes([255]) * len(dry)
    if auto_fixture:
        for weather in ('rain', 'snow'):
            assert render(profile='auto', auto_sample=weather)[0] == modes[weather], weather
            captured, _ = render(profile='auto', auto_sample=weather + '-observed')
            assert captured[3::4] == dry[3::4]
            assert all(base <= observed <= full for base, observed, full in zip(dry, captured, modes[weather])), weather
            assert dry != captured != modes[weather], weather
        for weather in ('dry', 'closed', 'closed-submit', 'stale-tick', 'stale-submit'):
            assert render(profile='auto', auto_sample=weather)[0] == dry, weather
        for control in ('neutral', 'other-vertex', 'blended', 'reusable'):
            assert render(profile='auto', auto_sample='rain', control=control)[0] == render(control=control)[0], control
    print(f'Terrain:25 / Terrain3:18: {device}; rain and snow brightened {brightened} inline and bindless pixels')
    return {'device': device, 'vertex_sha256': vertex_sha256,
            'fragment_sha256': fragment_sha256, 'brightened_inline_and_bindless': brightened,
            'neutral_combiner_byte_identical': True, 'alpha_equivalent': True,
            'startup_profile_and_override_equivalent': True,
            'fully_fogged_far_blended_missing_light_and_wrong_stage_equivalent': True,
            **({'automatic_fresh_rain_and_snow_equivalent': True, 'automatic_observed_intensity_0_8_preserved': True,
                'automatic_dry_closed_stale_and_unsupported_equivalent': True} if auto_fixture else {})}
