# northlight-test: requires=windows-exe,zig
"""Round-trip authored WMO liquid coverage through the D3D11 archive loader."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
from build_d3d11_liquids import MODF, ZERO, build, liquid_kinds


def chunk(name, data):
    return struct.pack('<4sI', name.encode()[::-1], len(data)) + data


def group(liquid_id, flags, origin, tiles, heights):
    w = len(tiles)
    header = bytearray(68)
    struct.pack_into('<I6f', header, 8, flags, -8, -8, -6, 32, 32, 7)
    struct.pack_into('<I', header, 52, liquid_id)
    grid = struct.pack('<4I3fH', w+1, 2, w, 1, *origin, 0)
    grid += b''.join(struct.pack('<If', 0, z) for z in heights)
    return chunk('MOGP', header + chunk('MLIQ', grid + tiles))


def terrain_styles():
    ground = bytearray(124 + 145*4)
    struct.pack_into('<2I', ground, 4, 15, 15)
    struct.pack_into('<I', ground, 20, 124)
    struct.pack_into('<3f', ground, 104, 100/3, 100/3, 5)
    ground[116:120] = b'TVCM'
    water = bytearray(256*12)
    struct.pack_into('<III', water, 255*12, len(water), 2, 0)
    for liquid, u in ((1, 6), (2, 7)):
        water += struct.pack('<2H2f4B2I', liquid, 0, 15, 15, u, 7, 1, 1, 0, 0)
    return chunk('MH2O', water) + chunk('MCNK', ground)


class Fixture:
    path = r'world\wmo\pool.wmo'
    header = bytearray(64)
    struct.pack_into('<I', header, 4, 4)
    struct.pack_into('<H', header, 60, 4)
    raw_position = (ZERO-1, 100, ZERO+2, 0, 90, 0)
    adt_placement = MODF.pack(0, 20, *raw_position, *([0]*10))
    adt = chunk('MWMO', path.encode()+b'\0') + chunk('MWID', bytes(4)) + chunk('MODF', adt_placement)
    global_placement = MODF.pack(0, 30, -1, 100, 2, 0, 90, 0, *([0]*10))
    providers = {
        r'world\maps\fixture\fixture_31_31.adt': adt,
        r'world\maps\fixture\fixture_31_32.adt': adt,
        r'world\maps\styles\styles_31_31.adt': terrain_styles(),
        r'world\maps\instance\instance.wdt': (chunk('MVER', struct.pack('<I', 18)) +
            chunk('MPHD', struct.pack('<I', 1)) + chunk('MAIN', bytes(64*64*8)) +
            chunk('MWMO', path.encode()+b'\0') + chunk('MODF', global_placement)),
        path: chunk('MOHD', header),
        path[:-4]+'_000.wmo': group(0, 0x2000, (0, 0, 0), b'\x03\x0f', [1, 1, 1, 1, 5, 1]),
        path[:-4]+'_001.wmo': group(50, 0x2000, (0, 16, 0), b'\x00', [3]*4),
        path[:-4]+'_002.wmo': group(50, 0x1809, (0, 30, 0), b'\x00', [3]*4),   # open to the sky, as Stormwind's canals
        path[:-4]+'_003.wmo': group(50, 0x1000, (0, 44, 0), b'\x00', [3]*4),   # neither indoors nor outdoors
    }

    def read(self, name):
        return self.providers[name]


out = fp.output_dir()
modern, legacy = out / 'indoor.bin', out / 'terrain.bin'
ocean = b'proceduralOceanDepthTex\0'
river = b'proceduralRiverDepthTex\0'
rows = [[1, 0, 0, 1] + [0]*11 + [0], [2, 0, 0, 0] + [0]*11 + [len(ocean)]]
kinds, terrain = liquid_kinds(rows, ocean+river)
assert kinds == {1: 1, 2: 1} and terrain == {1: 4, 2: 5}
assert build(Fixture(), modern, {20: 3, 50: 1}, terrain) == (1, 6, set())
raw = struct.pack('<8BQI3f146f', 15,15,1,7,7,1,1,1,1,0, 100/3,100/3,5, *([0]*145), 15)
packed = zlib.compress(raw)
legacy.write_bytes(struct.pack('<8sQI', b'NLLIQ11', 20+len(packed), 1) + packed +
                   struct.pack('<BBBQII', 7,31,31,20,len(packed),len(raw)) + b'fixture')

cc = [str(fp.zig()), 'cc', '-target', 'x86_64-windows-gnu', '-O2']
cxx = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-O2', '-UNDEBUG', '-std=c++17']
obj, exe = out / 'tinfl.obj', out / 'liquid-cache.exe'
subprocess.run([*cc, '-c', fp.src('miniz_tinfl.c'), '-o', obj], env=fp.zig_env(), check=True)
subprocess.run([*cxx, '-I', fp.REPO/'src/d3d11', fp.TESTS/'d3d11_liquid_cache.cpp', obj, '-o', exe],
               env=fp.zig_env(), check=True)
subprocess.run([exe, modern, legacy], check=True)
