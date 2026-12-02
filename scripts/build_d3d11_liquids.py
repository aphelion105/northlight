"""Cache authored terrain liquid cells and terrain floors for the x64 D3D11 camera."""
import argparse
from pathlib import Path
import re
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from regional_fog_builder import dbc
from world_scene_builder import Assets, blp_mips, chunks, decode_blp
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
            if blob[8] == 2 and blob[9] in (0, 1):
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


def tile(blob, kinds):
    parts = list(chunks(blob))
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
        types, _ = dbc(assets.read('DBFilesClient/LiquidType.dbc'))
        kinds = {row[0]: (1, 1, 2, 3)[row[3]] for row in types if row[3] < 4}
        with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
            new = Path(tmp)/'liquids.bin'
            index = []
            with new.open('w+b') as out:
                out.write(bytes(20))
                for name in sorted(assets.providers):
                    match = re.fullmatch(r'world\\maps\\([\w-]+)\\\1_(\d+)_(\d+)\.adt', name, re.ASCII)
                    if not match:
                        continue
                    region = match[1].encode('ascii')
                    x, y = map(int, match.groups()[1:])
                    if len(region) > 63 or max(x, y) >= 64:
                        continue
                    data = tile(assets.read(name), kinds)
                    if not data:
                        continue
                    packed = zlib.compress(data, 1)
                    index.append(struct.pack('<BBBQII', len(region), x, y, out.tell(), len(packed), len(data)) + region)
                    out.write(packed)
                if not index:
                    raise ValueError('No terrain liquid tiles found in client archives')
                directory = out.tell()
                out.writelines(index)
                out.seek(0)
                out.write(struct.pack('<8sQI', b'NLLIQ11', directory, len(index)))
            new.replace(output)
        print(f'{len(index)} terrain liquid tiles, {output.stat().st_size} bytes')
    finally:
        assets.close()


if __name__ == '__main__':
    main()
