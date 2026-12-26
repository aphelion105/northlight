"""Offscreen Vulkan GPU checks for the fog of a storm and for see-through effects in front of Tideglass water."""
from shutil import copy2
import struct

W, H = 320, 180


def _write_storm_atmosphere(path):
    """A forever-atmosphere.bin for Kalimdor with clear air in fair weather and thick fog in a storm."""
    header = struct.pack('<6I', 0x3141464E, 2, 1, 2, 0, 0)
    light = struct.pack('<2I5f8I', 1, 1, 0, 0, 0, 0, 0, 1, 0, 2, 0, 0, 0, 0, 0)
    fog = [0.] * 24
    fog[0], fog[1] = 8, 35
    thick = struct.pack('<12f24f4f', *(.2, .3, .6) * 4, *fog, 0, 0, 0, 1)
    empty = bytes(160)

    def key(param, layer):
        return struct.pack('<4I6f', param, 1440, param, 0, .8, .75, .65, .25, .35, .7) + layer + empty * 2
    path.write_bytes(header + light + key(1, empty) + key(2, thick) + bytes(96) * 2)


def _private_layer(fixture_dir, root):
    layer = root / 'layer'
    layer.mkdir(parents=True, exist_ok=True)
    for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
        copy2(fixture_dir / name, layer / name)
    return layer


def check_storm_fog(run_parallel, fixture_dir, root):
    """The imported fog follows the rain that the renderer tracks. The client's sky block keeps one value all storm."""
    layer = _private_layer(fixture_dir, root)
    _write_storm_atmosphere(root / 'forever-atmosphere.bin')

    def case(**options):
        return 3, dict(directory=layer, haze_scene='level', worldfog=1, rainfog=0, ao_strength=0, haze=0,
                       test_env={'NORTHLIGHT_TEST_ATMOSPHERE_TABLE': '1'}) | options
    (off, _), (fair, log), (storm, storm_log) = run_parallel([case(worldfog=0), case(), case(rain=1)])
    assert 'WORLDFOG atmosphere profile loaded' in log and 'WORLDFOG atmosphere profile loaded' in storm_log, storm_log[-2400:]
    fair_fog, storm_fog = (sum(max(abs(a - b) for a, b in zip(p, q)) > 20 for row, clear in zip(image, off) for p, q in zip(row, clear))
                           for image in (fair, storm))
    assert fair_fog == 0 and storm_fog > W * H // 4, (fair_fog, storm_fog)
    print(f'Storm fog: covers {storm_fog} pixels in rain and none in fair weather')


def check_effects_over_water(run_parallel, fixture_dir, root):
    """A see-through draw over the water stays in front of the new water, and the stock water does not show through it."""
    layer = _private_layer(fixture_dir, root)
    (root / 'water.ini').write_text('[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n', encoding='ascii')

    def case(surface, overlay, **env):
        return 3, dict(directory=layer, water_scene='surface', haze_scene='tideglass-surface', tideglass_surface=surface,
                       ao_strength=0, haze=0, depth_max=1, test_env={'NORTHLIGHT_TEST_WATER_OVERLAY': overlay} | env)
    overlays = ('none', 'alpha', 'additive')
    *results, (refused, log) = run_parallel([case(surface, overlay) for overlay in overlays for surface in (0, 1)] +
                                            [case(1, 'alpha', NORTHLIGHT_TEST_REFUSE_TARGET='stock liquid colour')])
    images = [image for image, _ in results]
    stock, painted = images[::2], images[1::2]
    checked = [(x, y) for y in range(136, 144) for x in range(262, 282)]
    gap = max(abs(a - b) for x, y in checked for a, b in zip(stock[0][y][x], painted[0][y][x]))
    assert gap > 20, f'stock and new water differ by only {gap} levels'
    for overlay, before, after, through in zip(overlays[1:], stock[1:], painted[1:], (.55, 1)):
        for x, y in checked:
            want = [min(255, new * through + max(0, seen - old * through))
                    for seen, old, new in zip(before[y][x][:3], stock[0][y][x], painted[0][y][x])]
            if max(before[y][x][:3]) == 255:
                continue
            assert all(abs(a - b) <= 2 for a, b in zip(after[y][x], want)), (overlay, x, y, before[y][x], after[y][x], want)
            assert after[y][x][3] == before[y][x][3], (overlay, 'alpha')
    assert all(refused[y][x] == stock[1][y][x] for x, y in checked) and 'keeps the stock liquid under rain' in log, log[-2400:]
    print(f'Effects over water: alpha and additive draws keep their colour in front of water that differs by {gap} levels')
