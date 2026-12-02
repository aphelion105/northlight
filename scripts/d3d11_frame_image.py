"""Convert raw gameplay frames to previews and measure contrast away from the HUD."""
from pathlib import Path
import struct


def inspect(path: Path):
    import numpy as np
    from PIL import Image

    data = path.read_bytes()
    width, height, fmt = struct.unpack_from('<3I', data)
    fp16 = fmt == 10
    if fmt not in (10, 28, 29, 87, 91) or not (width and height):
        raise ValueError(f'Unsupported captured frame {path.name}')
    image = np.frombuffer(data, dtype='<f2' if fp16 else np.uint8, offset=12).reshape(height, width, 4)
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


def verify(directory: Path, enabled: bool):
    names = ('opaque', 'world', 'pre-ui', 'present') if enabled else ('present',)
    report = {}
    if enabled and (directory / 'water-reflection.frame').exists():
        names = (*names, 'water-reflection')
    if enabled and (directory / 'menu-contact.frame').exists():
        names = (*names, 'menu-opaque', 'menu-contact')
    for name in names:
        path = directory / (name + '.frame')
        report[name] = inspect(path)
    if 'menu-contact' in report:
        import numpy as np
        from PIL import Image

        with Image.open(directory / 'menu-opaque.png') as before, Image.open(directory / 'menu-contact.png') as after:
            delta = np.abs(np.asarray(before, dtype=np.int16) - np.asarray(after, dtype=np.int16))
        report['menu-contact']['changed_pixels'] = int(np.any(delta > 2, axis=2).sum())
    for name in ('pre-ui', 'present') if enabled else ('present',):
        r = report[name]
        if r['terrain_nonblack'] < .25 or r['terrain_luma_p90'] - r['terrain_luma_p10'] < 5:
            raise ValueError(f'The {name} frame has insufficient visible world detail: {r}')
    return report
