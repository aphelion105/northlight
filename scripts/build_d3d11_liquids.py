"""Cache authored terrain liquids, terrain floors and WMO liquids for the x64 renderers."""
import argparse
from collections import defaultdict
from functools import lru_cache
from itertools import groupby
import math
from pathlib import Path
import re
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from instance_maps import read_wdt
from regional_fog_builder import dbc, names
from world_scene_builder import Assets, ZERO, blp_mips, chunks, decode_blp, matvec, placement, wmo_group
from extract_signatures import fnv1a64


def surface_identities(assets, path):
    rows, strings = dbc(assets.read('DBFilesClient/LiquidType.dbc'))
    textures = {}
    for row in rows:
        if row[14] != 2 or row[3] not in (2, 3):
            continue
        pattern = strings[row[15]:].split(b'\0', 1)[0].decode('ascii').lower()
        kind = 'Slime' if row[3] == 3 else 'Fel' if 'lavagreen' in pattern else 'Lava'
        for frame in range(1, 31) if '%d' in pattern else (1,):
            textures[pattern.replace('%d', str(frame))] = kind
    identities = {}
    for name, kind in textures.items():
        blob = assets.read(name)
        if not blob:
            continue
        for _, w, h, offset, size in blp_mips(blob):
            if w != 16 or h != 16:
                continue
            payloads = [decode_blp(blob, 16)[2]]
            if blob[8] == 2:
                payloads.append(blob[offset:offset+size])
            for payload in payloads:
                key = fnv1a64(payload)
                if identities.setdefault(key, kind) != kind:
                    raise ValueError('Conflicting liquid surface texture identity')
    if set(identities.values()) != {'Lava', 'Slime', 'Fel'}:
        raise ValueError('Missing stock liquid surface texture identities')
    path.write_text('// Generated from the 16x16 liquid animation mips in the client archives.\n' +
                    ''.join(f'case 0x{key:016x}ull: return LiquidSurface::{kind};\n'
                            for key, kind in sorted(identities.items())), encoding='ascii')


TILE_SIZE = 1600 / 3
LIQUID_STEP = TILE_SIZE / 128
WMO_CELL = struct.Struct('<BB13f')
MODF = struct.Struct('<2I12f4H')
MAP_FILE = re.compile(r'world\\maps\\([\w-]+)\\\1(?:_(\d+)_(\d+)\.adt|\.wdt)', re.ASCII)


def liquid_kinds(types, strings):
    kinds = {row[0]: (1, 1, 2, 3)[row[3]] for row in types if row[3] < 4}
    terrain = kinds.copy()
    styles = {b'proceduraloceandepthtex': 4, b'proceduralriverdepthtex': 5}
    for row in types:
        if kinds.get(row[0]) != 1:
            continue
        for offset in row[15:21]:
            texture = strings[offset:].split(b'\0', 1)[0].lower()
            if texture in styles:
                terrain[row[0]] = styles[texture]
                break
    return kinds, terrain


def tile(parts, kinds):
    water = next((data for tag, data in parts if tag == 'MH2O'), b'')
    if not water:
        return b''
    records = bytearray()
    for tag, ground in parts:
        if tag != 'MCNK':
            continue
        x, y = struct.unpack_from('<II', ground, 4)
        if max(x, y) >= 16:
            raise ValueError('Invalid terrain chunk coordinates')
        offset, count, _ = struct.unpack_from('<III', water, 12 * (y * 16 + x))
        if not count:
            continue
        heights, = struct.unpack_from('<I', ground, 20)
        if not heights or ground[heights-8:heights-4] != b'TVCM':
            continue
        floor = ground[heights:heights + 145*4]
        holes, = struct.unpack_from('<I', ground, 60)
        for i in range(count):
            liquid, fmt, low, high, u, v, w, h, mask, verts = struct.unpack_from('<2H2f4B2I', water, offset + 24*i)
            kind = kinds.get(liquid)
            if not kind or fmt > 2 or not w or not h or u+w > 8 or v+h > 8:
                continue
            n = (w+1)*(h+1) if verts and fmt != 2 and low != high else 1
            surface = water[verts:verts+4*n] if n > 1 else struct.pack('<f', low)
            size = (w*h+7)//8
            coverage = int.from_bytes(water[mask:mask+size], 'little') if mask else (1 << (w*h))-1
            if not coverage:
                continue
            if len(floor) != 580 or len(surface) != n*4 or (mask and mask+size > len(water)):
                raise ValueError('Truncated terrain liquid payload')
            records.extend(struct.pack('<8BQI', x, y, kind, u, v, w, h, n, coverage, holes))
            records.extend(ground[104:116])
            records.extend(floor)
            records.extend(surface)
    return records


def wmo_cells(group, root_flags, kinds):
    flags, = struct.unpack_from('<I', group, 8)
    if not flags & 0x2008:   # indoors, or outdoors like the canals of Stormwind
        return
    liquid = next((data for tag, data in chunks(group, 68) if tag == 'MLIQ'), None)
    if liquid is None:
        return
    vx, vy, w, h, ox, oy, oz = struct.unpack_from('<4I3f', liquid)
    first_tile = 30 + vx * vy * 8
    if not (0 < w <= 255 and 0 < h <= 255 and vx == w + 1 and vy == h + 1 and
            len(liquid) == first_tile + w * h and all(map(math.isfinite, (ox, oy, oz)))):
        raise ValueError('Invalid WMO liquid grid')
    tiles = liquid[first_tile:]
    first_wet = next((flag & 15 for flag in tiles if flag & 15 != 15), None)
    if first_wet is None:
        return
    liquid_id, = struct.unpack_from('<I', group, 52)
    if not root_flags & 4:
        liquid_id = 0 if liquid_id == 15 else liquid_id + 1
    liquid_id = liquid_id or first_wet + 1
    if liquid_id < 21:
        liquid_id = (14 if flags & 0x80000 else 13, 14, 19, 20)[(liquid_id - 1) & 3]
    kind = kinds.get(liquid_id)
    if not kind:
        return
    bounds = struct.unpack_from('<6f', group, 12)
    if not all(map(math.isfinite, bounds)) or any(bounds[i] > bounds[i+3] for i in range(3)):
        raise ValueError('Invalid WMO group bounds')
    for cell, flag in enumerate(tiles):
        if flag & 15 == 15:
            continue
        y, x = divmod(cell, w)
        points = []
        for px, py in ((x, y), (x+1, y), (x, y+1), (x+1, y+1)):
            height, = struct.unpack_from('<f', liquid, 34 + (py * vx + px) * 8)
            if not math.isfinite(height):
                raise ValueError('Invalid wet WMO liquid height')
            points.append((ox + px * LIQUID_STEP, oy + py * LIQUID_STEP, height))
        yield kind, bounds, points


def wmo_liquids(assets, path, kinds, failures):
    try:
        header = dict(chunks(assets.read(path)))['MOHD']
        groups, = struct.unpack_from('<I', header, 4)
        root_flags, = struct.unpack_from('<H', header, 60)
        if groups > 4096:
            raise ValueError('Invalid WMO group count')
    except (FileNotFoundError, KeyError, ValueError, struct.error):
        failures.add(path)
        return []
    result = []
    for i in range(groups):
        name = f'{path[:-4]}_{i:03d}.wmo'
        try:
            top, _ = wmo_group(assets.read(name))
            result.extend(list(wmo_cells(top['MOGP'], root_flags, kinds)))
        except (FileNotFoundError, KeyError, ValueError, struct.error):
            failures.add(name)
    return result


def add_placement(tiles, local_cells, entry, global_wmo=False):
    if not local_cells or not all(map(math.isfinite, entry[2:8])):
        return 0
    matrix, translation = placement(entry[2:5], entry[5:8], 1.)
    if global_wmo:
        translation = (-entry[4], -entry[2], entry[3])
    bottoms = {}
    for kind, bounds, points in local_cells:
        if bounds not in bottoms:
            bottoms[bounds] = translation[2] + sum(matrix[2][i] * bounds[i if matrix[2][i] >= 0 else i+3]
                                                     for i in range(3))
        world = [tuple(a+b for a, b in zip(matvec(matrix, point), translation)) for point in points]
        xs = [(ZERO - p[1]) / TILE_SIZE for p in world]
        ys = [(ZERO - p[0]) / TILE_SIZE for p in world]
        record = WMO_CELL.pack(255, kind, bottoms[bounds], *(v for point in world for v in point))
        for y in range(max(0, math.floor(min(ys))), min(63, math.floor(max(ys))) + 1):
            for x in range(max(0, math.floor(min(xs))), min(63, math.floor(max(xs))) + 1):
                tiles[x, y].extend(record)
    return len(local_cells)


def build(assets, output, kinds, terrain_kinds):
    index = []
    failures = set()
    terrain_count = indoor_count = 0

    @lru_cache(maxsize=None)
    def local_cells(path):
        return wmo_liquids(assets, path, kinds, failures)

    paths = (match for name in sorted(assets.providers) if (match := MAP_FILE.fullmatch(name)))
    with output.open('w+b') as out:
        out.write(bytes(20))
        for region, maps in groupby(paths, lambda match: match[1]):
            if len(region) > 63:
                continue
            terrain = {}
            indoors = defaultdict(bytearray)
            placements = set()
            for match in maps:
                blob = assets.read(match[0])
                if not blob:
                    continue
                if match[2] is None:
                    wdt = read_wdt(blob)
                    if wdt['global_wmo'] and wdt['mwmo'] and wdt['modf']:
                        path = wdt['mwmo'].replace('/', '\\').lower()
                        indoor_count += add_placement(indoors, local_cells(path), wdt['modf'], True)
                    continue
                x, y = int(match[2]), int(match[3])
                if max(x, y) >= 64:
                    continue
                parts = list(chunks(blob))
                data = tile(parts, terrain_kinds)
                if data:
                    terrain[x, y] = data
                root = dict(parts)
                wm_names = names(root, 'MWID', 'MWMO')
                for entry in MODF.iter_unpack(root.get('MODF', b'')):
                    name_id, uid = entry[:2]
                    if uid in placements or name_id >= len(wm_names):
                        continue
                    placements.add(uid)
                    indoor_count += add_placement(indoors, local_cells(wm_names[name_id]), entry)
            terrain_count += len(terrain)
            encoded = region.encode('ascii')
            for x, y in sorted(terrain.keys() | indoors.keys()):
                data = terrain.get((x, y), b'') + indoors.get((x, y), b'')
                packed = zlib.compress(data, 1)
                index.append(struct.pack('<BBBQII', len(encoded), x, y, out.tell(), len(packed), len(data)) + encoded)
                out.write(packed)
        if not index:
            raise ValueError('No authored liquid tiles found in client archives')
        directory = out.tell()
        out.writelines(index)
        out.seek(0)
        out.write(struct.pack('<8sQI', b'NLLIQ12', directory, len(index)))
    return terrain_count, indoor_count, failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--client', required=True, type=Path)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--output', type=Path)
    group.add_argument('--surface-identities', type=Path, help='Regenerate the stock liquid texture identity table')
    args = parser.parse_args()
    assets = Assets(client=args.client)
    try:
        if args.surface_identities:
            surface_identities(assets,args.surface_identities)
            return
        output = args.output.resolve()
        output.parent.mkdir(parents=True, exist_ok=True)
        kinds, terrain_kinds = liquid_kinds(*dbc(assets.read('DBFilesClient/LiquidType.dbc')))
        with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
            new = Path(tmp)/'liquids.bin'
            terrain_count, indoor_count, failures = build(assets, new, kinds, terrain_kinds)
            new.replace(output)
        print(f'{terrain_count} terrain liquid tiles, {indoor_count} WMO liquid cells, {output.stat().st_size} bytes')
        if failures:
            print(f'Skipped {len(failures)} unreadable WMO files: {", ".join(sorted(failures)[:8])}')
    finally:
        assets.close()


if __name__ == '__main__':
    main()
