#!/usr/bin/env python3
# northlight-test: requires=zig
"""Exercise liquid archive, tile and medium recovery with a deterministic worker and clock."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
vk = fp.SRC / 'vklayer'
# Two maps with a single water cell each in the legacy on-disk format.
chunks, entries = bytearray(), bytearray()
for name, level in ((b'fixture', 15), (b'other', 19)):
    raw = struct.pack('<8BQI3f146f', 15, 15, 1, 7, 7, 1, 1, 1, 1, 0, 100/3, 100/3, 5, *([0]*145), level)
    payload = zlib.compress(raw)
    entries += struct.pack('<BBBQII', len(name), 31, 31, 20+len(chunks), len(payload), len(raw)) + name
    chunks += payload
archive = out / 'northlight-liquids-d3d11.bin'
archive.write_bytes(struct.pack('<8sQI', b'NLLIQ11', 20+len(chunks), 2) + chunks + entries)

# Directory order is not a validity condition. The X and Y neighbours have
# different heights to catch a transposed lookup.
chunks.clear()
records = []
for x, y, level in ((32, 31, 16), (31, 32, 17), (31, 31, 15)):
    ground = [100/3 - (axis-31)*1600/3 for axis in (y, x)]
    raw = struct.pack('<8BQI3f146f', 15, 15, 1, 7, 7, 1, 1, 1, 1, 0, *ground, 5, *([0]*145), level)
    payload = zlib.compress(raw)
    records.append(struct.pack('<BBBQII', 7, x, y, 20+len(chunks), len(payload), len(raw)) + b'fixture')
    chunks += payload

def directory(name, rows, extra=b''):
    (out / name).write_bytes(struct.pack('<8sQI', b'NLLIQ11', 20+len(chunks), len(rows)) + chunks + b''.join(rows) + extra)

directory('unsorted.bin', records)
directory('duplicate.bin', [*records, records[0]])
directory('trailing.bin', records, b'\0')
directory('short.bin', [*records[:2], records[2][:-1]])
directory('dense.bin', [bytes((7, x, y)) + records[0][3:] for x in range(64) for y in range(64)])
directory('reads.bin', records)
directory('long.bin', [bytes((63, x, y)) + records[2][3:19] + b'm'*63 for x in range(64) for y in range(64)])

# Keep the real parser, futures, polling, error handling and publication. Only
# the launch point and wall clock are replaced. No Vulkan loader is needed.
def fixture(name):
    source = fp.src(name).read_text(encoding='utf-8')
    return source.replace('std::async(', 'launchJob(').replace('std::chrono::steady_clock::now()', 'testNow()')

tiles = fixture('water_liquid_tiles.h').replace('tinfl_decompress_mem_to_mem(', 'decodeTile(')
media = fixture('tideglass_liquid_media.h').replace('#include "../world/water_liquid_tiles.h"', '')
state = fixture('vklayer_device_state.inl')
upload = fixture('tideglass_liquid_medium.inl')
proxy = fixture('tideglass_surface_inputs.h')
start = proxy.index('\n', proxy.index('        v.splashes='))
(out / 'liquid_job_proxy.inc').write_text(
    proxy[proxy.index('    Tiles tiles;'):proxy.index('    Field field;')] +
    '    void supply(const std::filesystem::path& directory){const auto now=GetTickCount64();' +
    proxy[start:proxy.index('        float depth=0;', start)] + '\n    }\n', encoding='utf-8')
(out / 'liquid_job_types.inc').write_text(tiles + '\n' + media, encoding='utf-8')
(out / 'liquid_job_archive.inc').write_text(
    state[state.index('    struct UnderwaterArchive {'):state.index('    } underwaterArchive;') + len('    } underwaterArchive;')],
    encoding='utf-8')
(out / 'liquid_job_poll.inc').write_text(
    fixture('tideglass_liquid_archive.inl') + '\n' +
    upload[upload.index('// Null until the archive'):upload.index('// The media as a texture')],
    encoding='utf-8')
obj = out / 'liquid-tinfl.o'
exe = out / ('liquid-jobs' + ('.exe' if sys.platform == 'win32' else ''))
subprocess.run([fp.zig(), 'cc', '-O1', '-c', fp.src('miniz_tinfl.c'), '-o', obj], env=fp.zig_env(), check=True)
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O1', '-UNDEBUG', '-I', out, '-I', vk,
                  '-I', fp.SRC / 'world', fp.TESTS / 'liquid_archive_jobs.cpp', obj, '-o', exe])
subprocess.run([exe, archive], check=True, timeout=15)
