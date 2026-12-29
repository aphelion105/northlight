"""Convert raw gameplay frames to previews and measure contrast away from the HUD."""
from pathlib import Path
import struct


def captured_pixels(path: Path):
    import numpy as np

    data = path.read_bytes()
    if len(data) < 12:
        raise ValueError(f'Incomplete captured frame header in {path.name}')
    width, height, fmt = struct.unpack_from('<3I', data)
    if fmt not in (10, 28, 29, 87, 91) or not (width and height):
        raise ValueError(f'Unsupported captured frame {path.name}')
    image = np.frombuffer(data, dtype='<f2' if fmt == 10 else np.uint8, offset=12).reshape(height, width, 4)
    return image, fmt


def verify_menu(directory: Path, backdrop: str, require_hdr: bool):
    """Check the character scene itself. The UI can render even when flip loses RT0."""
    import numpy as np

    scene, fmt = captured_pixels(directory / 'menu-scene.frame')
    presented, output_format = captured_pixels(directory / 'menu-present.frame')
    if fmt != output_format or scene.shape != presented.shape:
        raise ValueError('Menu dimensions or format changed during presentation')
    if not np.isfinite(scene).all() or not np.isfinite(presented).all():
        raise ValueError('Non-finite menu color or alpha')
    if not np.array_equal(scene[:, :, 3], presented[:, :, 3]):
        raise ValueError('Menu presentation changed alpha')
    h, w, _ = scene.shape
    scale = 1.0 if fmt == 10 else 255.0
    peak = float(presented[:, :, :3].max()) / scale
    if require_hdr and (fmt != 10 or peak <= 1):
        raise ValueError('Expected an FP16 menu with HDR highlights')
    stats = {'backdrop': backdrop, 'dxgi_format': fmt, 'peak_rgb': peak}
    for name, image in [('scene', scene), ('present', presented)]:
        middle = image[h // 5:4 * h // 5, w // 4:7 * w // 10, :3]
        fraction = float((middle.max(axis=2) > scale / 255).mean())
        if fraction < 0.1:
            raise ValueError(f'Missing character backdrop in menu {name}')
        stats[name + '_visible_fraction'] = fraction
    # The right banner is fixed in the 16:9 Orc fixture. Its antialiased edge
    # is intentionally translucent. Only reject a loss of the opaque interior.
    if backdrop == 'orc' and w * 9 == h * 16:
        banner = scene[h * 567 // 1080:h * 718 // 1080, w * 1360 // 1920:w * 1554 // 1920, 3]
        opaque = float((banner >= scale * (254 / 255)).mean())
        if opaque < 0.90:
            raise ValueError('Orc banner lost opaque coverage')
        stats['banner_opaque_fraction'] = opaque
    return stats


def compare_fog_march(directory: Path):
    import numpy as np

    before, after = (directory / f'fog-march-{which}.frame' for which in ('before', 'after'))
    if not before.is_file() or not after.is_file():
        raise ValueError('Missing paired D3D11 fog captures. Check that authored fog and actor shadows ran with tiles.')
    old, old_format = captured_pixels(before)
    new, new_format = captured_pixels(after)
    if old_format != 10 or new_format != 10 or old.shape != new.shape:
        raise ValueError('Expected paired RGBA16F fog captures of the same size')
    if not np.isfinite(old).all() or not np.isfinite(new).all():
        raise ValueError('Non-finite samples in D3D11 fog captures')
    height, width = old.shape[:2]
    changed = old.view('<u2') != new.view('<u2')
    return {'width': width, 'height': height, 'pixels': width * height,
            'changed_pixels': int(changed.any(axis=2).sum()), 'changed_alpha_pixels': int(changed[:, :, 3].sum()),
            'max_absolute_channel_difference': float(np.abs(np.subtract(old, new, dtype=np.float32)).max())}


def inspect(path: Path):
    import numpy as np
    from PIL import Image

    image, fmt = captured_pixels(path)
    height, width = image.shape[:2]
    fp16 = fmt == 10
    rgb = image[:, :, :3].astype(np.float32)
    if fmt in (87, 91):
        rgb = rgb[:, :, ::-1]
    if fp16:
        if not np.isfinite(rgb).all():
            raise ValueError(f'Non-finite RGB values in {path.name}')
        if path.stem == 'present':
            rgb = np.maximum(0, rgb)
            rgb = np.where(rgb <= .0031308, rgb * 12.92, 1.055 * rgb ** (1 / 2.4) - .055)
        rgb *= 255
    png = np.clip(rgb, 0, 255).astype(np.uint8)
    Image.fromarray(png).save(path.with_suffix('.png'))
    if path.stem == 'water-reflection':
        covered = image[:, :, 3] > .5
        return {'width': width, 'height': height, 'covered_pixels': int(covered.sum()),
                'colored_pixels': int((covered & (png.max(axis=2) > 0)).sum())}
    # Mid-screen terrain band excludes action bars, player frames, minimap and sky.
    region = png[height*4//10:height*7//10, width//4:width*3//4]
    luma = region @ [.2126, .7152, .0722]
    low, high = np.percentile(luma, (10, 90))
    return {'width': width, 'height': height, 'dxgi_format': fmt,
            'terrain_luma_p10': round(float(low), 2), 'terrain_luma_p90': round(float(high), 2),
            'terrain_nonblack': round(float(np.mean(luma > 5)), 4)}


def quest_marker_present(directory: Path):
    import numpy as np

    image, fmt = captured_pixels(directory / 'present.frame')
    height, width = image.shape[:2]
    # The incomplete quest belongs to the right-hand NPC in the fixed Dalaran camera.
    x, y = round(.517 * width), round(.335 * height)
    radius = max(1, round(.006 * height))
    patch = image[y-radius:y+radius+1, x-radius:x+radius+1, :3].astype(np.float32)
    if fmt != 10:
        patch /= 255
        patch = np.where(patch <= .04045, patch / 12.92, ((patch + .055) / 1.055) ** 2.4)
    medians = np.median(patch, axis=(0, 1))
    brightest, darkest = float(max(medians)), float(min(medians))
    measured = [round(float(value), 4) for value in medians]
    if darkest < .06 or brightest-darkest > max(.02, .12*brightest):
        raise ValueError(f'The gray quest marker did not survive presentation (linear RGB {measured})')
    return {'linear_rgb': measured}


def verify(directory: Path, enabled: bool):
    names = ('opaque', 'world', 'pre-ui', 'present') if enabled else ('present',)
    report = {}
    if enabled and (directory / 'water-reflection.frame').exists():
        names = (*names, 'water-reflection')
    if enabled and (directory / 'puddles.frame').exists():
        names = (*names, 'puddles')
    if enabled and (directory / 'menu-contact.frame').exists():
        names = (*names, 'menu-opaque', 'menu-contact')
    if enabled and (directory / 'menu-gi-after.frame').exists():
        names = (*names, 'menu-gi-before', 'menu-gi-after')
    if enabled and (directory / 'menu-lighting-after.frame').exists():
        names = (*names, 'menu-lighting-before', 'menu-lighting-after')
    if enabled and (directory / 'menu-point-after.frame').exists():
        names = (*names, 'menu-point-before', 'menu-point-after')
    if enabled and (directory / 'menu-precipitation.frame').exists():
        names = (*names, 'menu-precipitation-before', 'menu-precipitation')
    if enabled and (directory / 'rain-streaks.frame').exists():
        names = (*names, 'rain-streaks-before', 'rain-streaks')
    if enabled and (directory / 'world-snow.frame').exists():
        names = (*names, 'world-snow-before', 'world-snow')
    for name in names:
        path = directory / (name + '.frame')
        report[name] = inspect(path)
    for before_name,after_name in (('opaque','puddles'),('menu-opaque','menu-contact'),('menu-gi-before','menu-gi-after'),
                                   ('menu-lighting-before','menu-lighting-after'),('menu-point-before','menu-point-after'),
                                   ('menu-precipitation-before','menu-precipitation'),('rain-streaks-before','rain-streaks'),
                                   ('world-snow-before','world-snow')):
        if after_name not in report:
            continue
        import numpy as np
        from PIL import Image

        with Image.open(directory / (before_name + '.png')) as before, Image.open(directory / (after_name + '.png')) as after:
            delta = np.abs(np.asarray(before, dtype=np.int16) - np.asarray(after, dtype=np.int16))
        report[after_name]['changed_pixels'] = int(np.any(delta > 2, axis=2).sum())
        before, before_fmt = captured_pixels(directory / (before_name + '.frame'))
        after, after_fmt = captured_pixels(directory / (after_name + '.frame'))
        if before.shape != after.shape or before_fmt != after_fmt:
            raise ValueError(f'The {after_name} capture changed the target layout')
        delta = np.abs(before[..., :3].astype(np.float32) - after[..., :3].astype(np.float32))
        report[after_name]['changed_raw_pixels'] = int(np.any(delta > (.002 if after_fmt == 10 else 1), axis=2).sum())
        report[after_name]['changed_alpha_pixels'] = int(np.count_nonzero(before[..., 3] != after[..., 3]))
    for name in ('pre-ui', 'present') if enabled else ('present',):
        r = report[name]
        if r['terrain_nonblack'] < .25 or r['terrain_luma_p90'] - r['terrain_luma_p10'] < 5:
            raise ValueError(f'The {name} frame has insufficient visible world detail: {r}')
    return report
