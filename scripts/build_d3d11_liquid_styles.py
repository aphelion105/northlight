"""Bake the authored whole-day ocean and river colours for D3D11 Tideglass."""
import argparse
from collections import defaultdict
from functools import lru_cache
import math
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from regional_fog_builder import dbc
from world_scene_builder import Assets


def mean_colour(row):
    count = row[1]
    times = row[2:2 + count]
    values = row[18:18 + count]
    if not 0 < count <= 16 or times[-1] >= 2880 or any(a >= b for a, b in zip(times, times[1:])):
        return (-1.,) * 3
    durations = [b - a for a, b in zip(times, (*times[1:], times[0] + 2880))]
    return tuple(sum(d * (((a >> shift) & 255) + ((b >> shift) & 255))
                     for d, a, b in zip(durations, values, (*values[1:], values[0]))) / (2 * 2880 * 255)
                 for shift in (16, 8, 0))


def bake(assets):
    def table(name):
        return dbc(assets.read(f'DBFilesClient/{name}.dbc'))

    bands = {row[0]: row for row in table('LightIntBand')[0]}

    @lru_cache(maxsize=None)
    def palette(profile):
        rows = [bands.get((profile - 1) * 18 + slot + 1) for slot in (15, 17)]
        return tuple(v for band in rows for v in (mean_colour(band) if band else (-1.,) * 3))

    base = {}
    locals_ = defaultdict(list)
    fallback = None
    for row in table('Light')[0]:
        where = struct.unpack('<5f', struct.pack('<5I', *row[2:7]))
        colour = palette(row[7])
        if not any(where[:3]):
            base[row[1]] = (0.,) * 5 + colour
            if row[0] == 1:
                fallback = base[row[1]]
        elif all(map(math.isfinite, where)) and 0 <= where[3] < where[4] and max(colour) >= 0:
            # Transform authored terrain-map coordinates in the same order as the client.
            x, z, y, inner, outer = (v / 36 for v in where)
            zero = 51200 / 3
            locals_[row[1]].append((zero - y, zero - x, z, inner, outer) + colour)

    maps, strings = table('Map')
    payloads = []
    for row in maps:
        name = strings[row[1]:].split(b'\0', 1)[0].lower()
        origin = base.get(row[0], fallback)
        if not origin or min(origin[5:]) < 0 or not re.fullmatch(rb'[a-z0-9_\-]{1,63}', name):
            continue
        lights = [origin, *locals_[row[0]]]
        if len(lights) > 2048:
            raise ValueError(f'Too many authored lights for {name.decode("ascii")}')
        payloads.append(struct.pack('<BH', len(name), len(lights)) + name +
                        b''.join(struct.pack('<11f', *light) for light in lights))
    if not payloads:
        raise ValueError('No authored liquid styles in the client archives')
    return struct.pack('<8sI', b'NLSTYLE1', len(payloads)) + b''.join(payloads)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--client', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    assets = Assets(client=args.client)
    try:
        data = bake(assets)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(data)
        print(f'Authored liquid styles: {len(data)} bytes')
    finally:
        assets.close()


if __name__ == '__main__':
    main()
