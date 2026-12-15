#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exact static-shadow worker selection, portable CPU fixture; never starts the game."""
from pathlib import Path
import struct
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
# All alpha values, one partial word, two faces sharing a material and
# another material cropped completely out of the selected region.
vertices = [(x+offset, y, 0, 0, 0, 1, x, y)
            for offset in (0, 90) for x, y in ((0, 0), (1, 0), (1, 1), (0, 1))]
faces = [(0, 1, 2, 0), (0, 2, 3, 0), (4, 5, 6, 1)]
pixels = bytes(channel for alpha in [*range(256), 128] for channel in (255, 0, 64, alpha))
material = struct.pack('<3f2IfI', 1, 1, 1, 257, 1, .5, len(pixels)) + pixels
model = (struct.pack('<4s4I', b'FGS2', 2, len(vertices), len(faces), 2)
         + b''.join(struct.pack('<8f', *vertex) for vertex in vertices)
         + b''.join(struct.pack('<4I', *face) for face in faces) + material * 2)
(out/('0' * 64 + '.fgs')).write_bytes(model)
(out/'coverage.fg3').write_bytes(struct.pack('<4s2I32s3I6f9f3f', b'FGS3', 3, 1, bytes(32), 1, 0, 2,
                                             0, 0, 0, 91, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0))
for flags, name in ((['-O2'], 'release'), (['-O0', '-g'], 'debug')):
    exe = out/(name+'.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                    '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *flags, *fp.test_include_flags(),
                    str(fp.TESTS/'test_static_shadow_selection.cpp'), str(fp.src('world_gi.cpp')),
                    '-o', str(exe)], env=fp.zig_env(), check=True)
    subprocess.run([str(exe.resolve())], cwd=out, check=True)
