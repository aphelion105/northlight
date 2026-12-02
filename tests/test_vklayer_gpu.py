#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""The Vulkan layer on a real device, without the game: loader handshake, world-pass detection, the
injected passes (off, marker, depth inset, world grid, contact AO) through the effect host, its scene copy and
pass timing, the water and effect masks on a synthetic world pass, and the\nversion.dll loader stub enabling the layer with no loader settings in the environment.
See tests/vklayer_gpu.cpp."""
from pathlib import Path
import os
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402

W, H = 320, 180
BOX = (W * 3 // 8, H * 3 // 8, W * 3 // 8 + W // 4, H * 3 // 8 + H // 3)   # x0, y0, x1, y1 (exclusive)
SKY_ROWS = H // 4

out = fp.output_dir()
layer_dir = out / 'layer'
subprocess.run([sys.executable, str(fp.REPO / 'scripts' / 'build_vulkan_layer.py'), '--out', str(layer_dir)], check=True)
exe = out / 'vklayer-gpu.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Werror',
                '-I', str(layer.headers(None)), str(fp.TESTS / 'vklayer_gpu.cpp'), '-o', str(exe), '-lversion'],
               env=fp.zig_env(), check=True)

# The mask quads' shaders, and a manifest that names the liquid pixel shader like the client's psLiquid.
shaders = out / 'vklayer-shaders'
shaders.mkdir(exist_ok=True)
for source, name in (('vklayer_quad.vert', 'quad.vert.spv'), ('vklayer_quad.frag', 'quad.frag.spv'),
                     ('vklayer_liquid.frag', 'liquid.frag.spv')):
    subprocess.run([str(layer.glslang(None)), '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / name),
                    str(fp.TESTS / source)], check=True, capture_output=True)
(shaders / 'manifest.txt').write_text('record 0123456789abcdef0123456789abcdef pixel ps_3_0 liquid.frag.spv\n'
                                      'name psLiquidWater:0\n', encoding='ascii')


def run(mode, quads=False, color_only=False, recreate=False, frost_frames=False, **settings):
    """Run one frame with NORTHLIGHT_VKLAYER_MARKER=mode, with the mask quads when quads is set; returns
    (pixels as (b, g, r, a) rows, layer log)."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith('NORTHLIGHT_VKLAYER_') and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
    env.update(VK_ADD_LAYER_PATH=str(layer_dir), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
               VK_LOADER_LAYERS_DISABLE='~implicit~',   # ReShade and other implicit layers stay out
               NORTHLIGHT_VKLAYER_MARKER=str(mode), GX_VULKAN_SHADERS=str(shaders))
    env.update({f'NORTHLIGHT_VKLAYER_{k.upper()}': str(v) for k, v in settings.items()})
    if frost_frames:
        env["NORTHLIGHT_TEST_FROST_FRAMES"] = "1"
    if color_only:
        env['NORTHLIGHT_TEST_COLOR_ONLY'] = '1'
    if recreate:
        env['NORTHLIGHT_TEST_RECREATE_DEVICE'] = '1'
    image = out / f'frame-mode{mode}.bgra'
    result = subprocess.run([str(exe), str(image)] + ([str(shaders)] if quads else []), env=env,
                            capture_output=True, text=True, timeout=60)
    print(f'mode {mode}: {result.stdout.strip()} {result.stderr.strip()}')
    assert result.returncode == 0, f'mode {mode} exited {result.returncode}'
    data = image.read_bytes()
    if recreate:
        for suffix in ('.second', '.after-destroy'):
            assert Path(str(image) + suffix).read_bytes() == data, f'device lifetime changed pixels in {suffix}'
    assert len(data) == W * H * 4
    pixels = [[tuple(data[(y * W + x) * 4:(y * W + x) * 4 + 4]) for x in range(W)] for y in range(H)]
    return pixels, (layer_dir / 'northlight-vklayer.log').read_text(encoding='utf-8', errors='replace')


WHITE, MAGENTA = (255, 255, 255, 255), (255, 0, 255, 255)

# Off: the layer loads and passes everything through.
pixels, log = run(0)
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'vklayer-gpu.exe' in log, log[:400]
assert 'first injection' not in log, 'mode 0 injected a pass'
assert all(p == WHITE for row in pixels for p in row), 'mode 0 changed the frame'

# Marker: the pass with five secondaries is taken for the world pass; magenta 160x160 at 48,48.
pixels, log = run(1)
assert 'MARKER first injection after world pass' in log and 'executes=5' in log, log[-600:]
assert pixels[100][100] == MAGENTA and pixels[48][48] == MAGENTA and pixels[H - 1][207] == MAGENTA
assert pixels[47][47] == WHITE and pixels[100][208] == WHITE and pixels[10][300] == WHITE


# Contact AO with the fallback projection (no per-draw data here): darkens the background around the
# nearer box, leaves open background, the box face and the sky alone.
def luma(p):
    return min(p[:3])


def ring(pixels, inner, outer):
    """Background pixels whose distance to the box is in [inner, outer] (Chebyshev), below the sky."""
    x0, y0, x1, y1 = BOX
    for y in range(SKY_ROWS + outer, H):
        for x in range(W):
            d = max(x0 - x, x - (x1 - 1), y0 - y, y - (y1 - 1))
            if inner <= d <= outer:
                yield pixels[y][x]


pixels, log = run(3, live_projection=0)
assert 'CONTACTAO first injection after world pass' in log and 'executes=5' in log, log[-600:]
assert 'EFFECTHOST freed 1 frame(s) with view' in log, 'the effect host did not free its frame with the world views'
# The effect host timed each pass and logged the times when the device went.
timing = [line for line in log.splitlines() if 'EFFECTS gpu ms per pass (device destroyed, 1 world passes)' in line]
assert timing, log[-800:]
times = {name: float(ms) for name, ms in (item.rsplit(' ', 1) for item in timing[0].split(': ', 1)[1].split(', '))}
print(f'pass times (ms): {times}')
assert set(times) == {'ao masks', 'ao', 'ao filter', 'ao composite'}, times
assert all(0 <= ms < 50 for ms in times.values()), times
sky = [p for row in pixels[:SKY_ROWS - 8] for p in row]
assert all(p == WHITE for p in sky), f'sky darkened: min {min(map(luma, sky))}'
near_box = min(map(luma, ring(pixels, 1, 6)))
open_ground = min(luma(pixels[y][x]) for y in range(H - 20, H) for x in range(8))
box_face = min(luma(pixels[y][x]) for y in range(BOX[1] + 16, BOX[3] - 16) for x in range(BOX[0] + 16, BOX[2] - 16))
print(f'contact AO: next to the box {near_box}, open background {open_ground}, box face {box_face}')
assert near_box <= 245, 'no occlusion next to the nearer box'   # 239 on an RTX 3080: subtle by design
assert open_ground >= 250 and box_face >= 250, 'flat surfaces were darkened'
assert all(p[0] == p[1] == p[2] and p[3] == 255 for row in pixels for p in row), 'AO tinted the colour'

# Strength scales it: 200 percent is darker, 0 percent is a no-op.
pixels, _ = run(3, live_projection=0, ao_strength=200)
stronger = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO at 200 percent: next to the box {stronger}')
assert stronger <= near_box - 8, 'AO strength has no effect'
pixels, _ = run(3, live_projection=0, ao_strength=0)
assert all(luma(p) >= 254 for row in pixels for p in row), 'strength 0 still darkened the frame'

# Masks: the effect quad (left half) and the water quad (right half) keep AO off the ring around the box.
pixels, log = run(3, quads=True, live_projection=0, ao_strength=200)
assert 'class=fixedfunction' in log and 'class=liquid' in log, 'quad pipelines not classified'
assert 'MASKS no variant' not in log, log[-1500:]
assert 'water=1 effect=1' in log, [line for line in log.splitlines() if 'MASKS' in line]
masked = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO with the masks: next to the box {masked}')
assert masked >= 254, 'AO darkened pixels under the effect or water quad'
assert all(p == WHITE for row in pixels for p in row), 'the quads or the masks changed the frame'

# Without the masks the same frame is darkened again.
pixels, _ = run(3, quads=True, live_projection=0, ao_strength=200, masks=0)
assert min(map(luma, ring(pixels, 1, 6))) <= near_box, 'masks=0 still kept AO off'

# The effect host's scene copy (debug 8): AO at 200 percent, then the copy taken before it put back. The
# frame comes out unchanged only if the copy holds the scene.
pixels, log = run(3, live_projection=0, ao_strength=200, ao_debug=8)
assert 'scene copy back ' in log, log[-800:]
assert all(p == WHITE for row in pixels for p in row), 'the scene copy did not restore the frame'

# The depth inset (mode 2) through the host: raw depth in red, (1 - depth) * 40 in blue; background at .9.
pixels, log = run(2)
assert 'DEPTHVIEW first injection after world pass' in log, log[-600:]
inset = pixels[48 + 40][48 + 40]   # uv (.5, .89): background below the box
print(f'depth inset: {inset}')
assert inset[0] == 255 and inset[1] == 0 and 228 <= inset[2] <= 231 and inset[3] == 255, inset
assert pixels[47][47] == WHITE and pixels[48 + H // 4][48 + W // 4] == WHITE

# The world grid (mode 4) runs through the host; without a client camera it draws nothing.
pixels, log = run(4)
assert 'WORLDGRID first injection after world pass' in log, log[-600:]
assert all(p == WHITE for row in pixels for p in row), 'the grid drew without a camera'

# The mask view (debug 6): red effect coverage on the left, blue water on the right, nothing in the sky.
pixels, _ = run(3, quads=True, live_projection=0, ao_debug=6)
assert pixels[150][40] == (0, 0, 255, 255), pixels[150][40]
assert pixels[150][280] == (255, 0, 0, 255), pixels[150][280]
assert pixels[10][40] == (0, 0, 0, 255) and pixels[10][280] == (0, 0, 0, 255)
# Only explicit marker mode may paint a colour-only render pass.
pixels, _ = run(3, color_only=True)
assert all(pixel == WHITE for row in pixels for pixel in row), 'AO modified a pass without depth'

# Build mask variants on two devices and render again after destroying the first.
pixels, _ = run(3, quads=True, recreate=True, live_projection=0, ao_debug=6)
assert pixels[150][40] == (0, 0, 255, 255) and pixels[150][280] == (255, 0, 0, 255)

# The version.dll loader stub, as installed in the client folder: the exe beside version.dll and
# northlight/, nothing in the environment. The layer loads and runs contact AO, its default.
sys.path.insert(0, str(fp.REPO / 'scripts'))
import package_vulkan_layer as package  # noqa: E402
client = out / 'stub-client'
if client.exists():
    import shutil
    shutil.rmtree(client)
(client / 'northlight').mkdir(parents=True)
package.build_stub(client)
for name in package.LAYER_FILES:
    (client / 'northlight' / name).write_bytes((layer_dir / name).read_bytes())
(client / exe.name).write_bytes(exe.read_bytes())
env = {k: v for k, v in os.environ.items()
       if not k.startswith(('NORTHLIGHT_', 'VK_')) and k != 'GX_VULKAN_SHADERS'}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'
image = client / 'frame.bgra'
result = subprocess.run([str(client / exe.name), str(image)], env=env, capture_output=True, text=True, timeout=60)
print(f'stub: {result.stdout.strip()} {result.stderr.strip()}')
assert result.returncode == 0, f'stub run exited {result.returncode}'
log = (client / 'northlight' / 'northlight-vklayer.log').read_text(encoding='utf-8', errors='replace')
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'marker=3' in log, log[:400]
assert 'CONTACTAO first injection after world pass' in log, log[-600:]
data = image.read_bytes()
pixels = [[tuple(data[(y * W + x) * 4:(y * W + x) * 4 + 4]) for x in range(W)] for y in range(H)]
stub_ring = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO through the stub: next to the box {stub_ring}')
assert stub_ring == near_box, 'the stub run differs from the environment run'
# Distinguish solid snow from rain and ignore an unrelated weather program.
# The uniform white scene isolates grazing-angle rim loss from AO.
manifest = shaders / 'manifest.txt'
original = manifest.read_bytes()
try:
    for weather in ('snowpoint', 'rain', 'sand', 'patter'):
        manifest.write_bytes(original + f'record abc pixel ps_3_0 quad.frag.spv\nname {weather}:0\n'.encode('ascii'))
        frame, log = run(3, quads=True, ao_strength=0, masks=0)
        changed = sum(p[:3] != WHITE[:3] for row in frame for p in row)
        assert all(p[3] == 255 for row in frame for p in row)
        if weather == 'snowpoint':
            assert changed > 0 and 'snow lens ' in log and 'rain lens ' not in log, (changed,log[-1000:])
            dry, _ = run(3, quads=True, ao_strength=0, masks=0, snow_lens=0, snow_frost=0)
            assert all(p == WHITE for row in dry for p in row)
            rim, frost_log = run(3, quads=True, ao_strength=0, masks=0, snow_lens=0, frost_frames=True)
            assert 'frost coating' in frost_log and any(p != WHITE for row in rim for p in row)
            assert all(p == WHITE for row in rim[H*2//5:H*3//5] for p in row[W*2//5:W*3//5])
        elif weather == 'sand':
            assert changed > 0 and 'sand veil' in log and 'sand grains' in log and 'rain lens ' not in log
            dry, _ = run(3, quads=True, ao_strength=0, masks=0, sand_lens=0)
            assert all(p == WHITE for row in dry for p in row)
        elif weather == 'rain':
            assert 4 < changed < W*H//8 and 'rain lens ' in log, (changed,log[-1000:])
            dry, dry_log = run(3, quads=True, ao_strength=0, masks=0, rain_lens=0)
            assert all(p == WHITE for row in dry for p in row) and 'rain lens ' not in dry_log
        else:
            assert changed == 0 and 'rain lens ' not in log, changed
finally:
    manifest.write_bytes(original)
print('vklayer gpu: all checks passed')
