#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers,glslang
"""Vulkan layer helpers (src/vklayer/vklayer_logic.h): projection decode, fallback, northlight.debug.ini, push constants."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from vklayer_spell_fold_shaders import include_flags

exe = fp.output_dir() / ('vklayer-logic' + ('.exe' if sys.platform == 'win32' else ''))
archives = []
for revision, kind in ((11, 1), (12, 4)):
    raw = struct.pack('<8BQI3f', 0, 0, kind, 0, 0, 1, 1, 1, 1, 0, 0, 0, 1)
    raw += bytes(145 * 4) + struct.pack('<f', 8)
    if revision == 12:
        raw += struct.pack('<2B13f', 255, 3, 2, -15, -15, 5, -7, -15, 9, -15, -7, 5, -7, -7, 9)
    packed = zlib.compress(raw)
    path = fp.output_dir() / f'liquids-v{revision}.bin'
    path.write_bytes(struct.pack('<8sQI', f'NLLIQ{revision}'.encode('ascii'), 20 + len(packed), 1) + packed
                     + struct.pack('<3BQ2I', 8, 32, 32, 20, len(packed), len(raw)) + b'kalimdor')
    archives.append(str(path))
flags = [str(fp.zig()), 'c++', '-std=c++23', '-O1', '-Wall', '-Wextra', '-Werror',
         '-I', fp.SRC / 'vklayer', '-I', fp.SRC / 'world', '-I', fp.SRC / 'gi', '-I', fp.SRC / 'core',
         '-I', fp.REPO / 'tideglass' / 'src', *fp.test_include_flags(), *include_flags()]
# Scope the C++ language override to miniz so it cannot affect the link.
inflate = fp.output_dir() / 'vklayer-inflate.o'
fp.build_fixture([*flags, '-x', 'c++', '-c', fp.SRC / 'miniz' / 'miniz_tinfl.c', '-o', inflate])
fp.build_fixture([*flags, fp.TESTS / 'vklayer_logic.cpp', fp.src('world_gi.cpp'), inflate, '-o', exe])
result = subprocess.run([str(exe), '--liquids', *archives], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
