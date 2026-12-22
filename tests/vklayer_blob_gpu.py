"""The blob shadow decal filter in the layer's offscreen GPU fixture (src/vklayer/blob_shadow.inl).

The fixture draws the stock-material quad twice, left half and right half. The left draw samples bindless element 0 and is
the control; the right draw's per-draw record points at element 1, a 32x32 image holding the client's decal, with the
client's DST_COLOR*ZERO modulate and a black pixel shader. A drawn right half is black, a hidden one shows the background,
a faded one shows a fraction of it."""
import os
from pathlib import Path
import subprocess

import build_vulkan_layer as layer
import vk_validation
import northlight_paths as fp

W, H = 320, 180
LEFT, RIGHT = (120 * W + 80) * 4, (120 * W + 240) * 4


def check_blob_decal(out, exe, runtime, *, validation_logs):
    out.mkdir(exist_ok=True)
    shaders = out / 'blob-shaders'
    shaders.mkdir(exist_ok=True)
    tool = layer.glslang(None)
    for source, name in ((fp.TESTS / 'vklayer_wmo.vert', 'wmo.vert.spv'), (fp.TESTS / 'vklayer_blob.frag', 'blob.frag.spv')):
        subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / name), str(source)],
                       check=True, capture_output=True)
    (shaders / 'manifest.txt').write_text('record 10000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\n'
                                          'name MapObjDiffuse_T1:0\n', encoding='ascii')
    settings_root = out / 'blob-settings-root'
    settings_root.mkdir(exist_ok=True)
    log_path = Path(runtime) / 'northlight.vulkan.log'

    def render(name, blob_shadows, strength, *, terrain_shadow=False, family=True, path='record'):
        image = out / f'blob-{path}-{name}.bgra'
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(shaders),
                   NORTHLIGHT_VKLAYER_MARKER='3', NORTHLIGHT_TEST_BLOB_DECAL='blob.frag.spv', NORTHLIGHT_TEST_BLOB_DECAL_PATH=path,
                   NORTHLIGHT_TEST_SETTINGS_ROOT=str(settings_root), NORTHLIGHT_TEST_BLOOM='0',
                   NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE='none', NORTHLIGHT_TEST_REGIONAL_APPEARANCE='0',
                   NORTHLIGHT_TEST_REGIONAL_FOG='0')
        vk_validation.from_knob(env, logs=validation_logs)
        if family:
            env['NORTHLIGHT_VKLAYER_EVIDENCE'] = 'Shadows'
        if terrain_shadow:
            env['NORTHLIGHT_TEST_BLOB_TERRAIN_SHADOW'] = '1'
        (settings_root / 'northlight-quality.ini').write_text(
            '[Quality]\nBlobShadows=%d\nBlobShadowStrength=%d\nActorShadows=1\nWorldShadows=1\nShadowStrength=0\nAutoCavity=0\nAOStrength=0\n'
            'HorizonHaze=0\nNightBrightness=0\nWorldFog=0\nFogClouds=0\nLocalLights=0\nGI=0\nSkyClouds=0\n'
            'AuroraStrength=0\nCelestialEffects=0\nSpellFog=0\n' % (blob_shadows, strength), encoding='ascii')
        run = subprocess.run([str(exe), str(image), str(shaders)], env=env, capture_output=True, text=True, timeout=60)
        assert run.returncode == 0, (name, run.stdout, run.stderr)
        log = log_path.read_text(encoding='utf-8', errors='replace')
        (out / f'blob-{path}-{name}.log').write_text(log, encoding='utf-8')
        assert 'LAYER VK_LAYER_NORTHLIGHT loaded' in log, log[:400]
        data = image.read_bytes()
        assert len(data) == W * H * 4
        return data[LEFT:LEFT + 3], data[RIGHT:RIGHT + 3], log

    result = {}
    for path in ('record', 'inline'):   # the per-draw record (bindless set 2) and the client's own set 0
        drawn_left, hidden_right, log = render('hidden', 0, 100, path=path)   # BlobShadows=0: strength 0, the filter is active
        assert 'BLOBSHADOW decal' in log, log[-1500:]
        if path == 'inline':
            assert 'BLOBSHADOW inline hit' in log, log[-1500:]
        background = hidden_right[0]
        assert drawn_left == bytes(3), f'{path}: the control draw changed: {drawn_left!r}'
        assert background > 40 and hidden_right == bytes([background]) * 3, f'{path}: the decal was not hidden: {hidden_right!r}'

        cases = {   # name: (BlobShadows, strength, terrain shadow, family on) -> right pixel
            'strength0': ((1, 0, True, True), bytes([background]) * 3),
            'strength100': ((1, 100, True, True), bytes(3)),
            'no-terrain-shadow': ((1, 50, False, True), bytes(3)),
        }
        for name, ((blob, strength, terrain, family), expected) in cases.items():
            left, right, log = render(name, blob, strength, terrain_shadow=terrain, family=family, path=path)
            assert left == bytes(3), (path, name, left)
            assert right == expected, (path, name, right, expected)

        left, faint, log = render('strength50', 1, 50, terrain_shadow=True, path=path)
        assert 'BLOBSHADOW faint pipeline' in log, log[-1500:]
        assert left == bytes(3), (path, left)
        assert all(abs(c - background // 2) <= 2 for c in faint), (path, faint, background)
        print(f'blob decal ({path}): background {background}, faded to {faint[0]} at strength 50')
        result[path] = {'background': background, 'faded_at_50': faint[0]}
    return result
