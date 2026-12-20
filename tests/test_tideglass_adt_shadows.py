# northlight-test: requires=windows-exe,zig
"""Exercise mixed present and absent MCSH layers through the production ADT decoder."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp


def chunk(tag, data):
    return struct.pack('<4sI', tag, len(data)) + data


def cell(index, mode):
    header = bytearray(128)
    struct.pack_into('<IIII', header, 0, 1, index % 16, index // 16, 1)
    body = bytearray()
    for field, tag, data in ((20, b'TVCM', bytes(580)), (24, b'RNCM', bytes((0, 0, 127)) * 145),
                             (28, b'YLCM', bytes(16))):
        struct.pack_into('<I', header, field, 136 + len(body))
        body += chunk(tag, data)
    if mode != 'absent':
        offset = 136 + len(body)
        size = 511 if mode == 'short' else 512
        struct.pack_into('<II', header, 44, 0 if mode == 'no-offset' else offset, 0 if mode == 'no-size' else size)
        body += chunk(b'HSCM', bytes([0xA5]) * size)
    return chunk(b'KNCM', header + body)


SOURCE = r"""
#include "world/world_adt.h"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iterator>
int main(int argc, char** argv) {
    using namespace water::world;
    AdtTile tile;
    assert(argc == 5);
    for (int i = 1; i < argc; ++i) {
        std::ifstream file(argv[i], std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
        auto error = DecodeAdt({bytes.data(), bytes.size()}, AdtAlphaFormat::Packed4, 32u<<20, tile);
        assert(error == (i == 1 ? AdtError::None : AdtError::Layout));
        // Failed replacements must leave the entire accepted tile intact.
        assert(tile.cells.size() == 256);
        for (size_t j = 0; j < tile.cells.size(); ++j) {
            const auto& c = tile.cells[j];
            assert(!c.indices.empty() && bool(c.flags & 1) == bool(j % 2));
            assert(c.shadow.size() == (j % 2 ? 512 : 0));
            assert(std::all_of(c.shadow.begin(), c.shadow.end(), [](auto v){return v == 0xA5;}));
        }
    }
}
"""

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    source = root / 'check.cpp'
    source.write_text(SOURCE, encoding='ascii')
    exe = root / 'check.exe'
    include = fp.REPO / 'tideglass/src'
    command = [fp.zig(), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
               '-I', include, source, include / 'world/world_adt.cpp', '-o', exe]
    subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True)
    prefix = chunk(b'REVM', struct.pack('<I', 18)) + chunk(b'XETM', b'tileset\\rock.blp\0')
    prefix += b''.join(chunk(tag, b'') for tag in (b'XDMM', b'DIMM', b'FDDM'))
    rest = b''.join(cell(i, 'full' if i % 2 else 'absent') for i in range(1, 256))
    paths = []
    for mode in ('absent', 'no-offset', 'no-size', 'short'):
        path = root / (mode + '.adt')
        path.write_bytes(prefix + cell(0, mode) + rest)
        paths.append(path)
    subprocess.run([exe, *paths], check=True, timeout=30)
print('PASS Mixed ADT shadows and malformed replacement handling')
