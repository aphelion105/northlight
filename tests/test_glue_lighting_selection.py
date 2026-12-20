#!/usr/bin/env python3
# northlight-test: requires=client,windows-exe,zig
"""Compare x86 light selection, M2 scheduling and pass ordering against the 12340 client."""
from pathlib import Path
import hashlib
import os
import subprocess
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

client = fp.client_root() / 'Wow.exe'
subprocess.run([sys.executable, str(fp.REPO / 'scripts/generate_glue_lighting_selection.py'), '--check'], check=True)
original_hash = hashlib.sha256(client.read_bytes()).hexdigest()
test_env = os.environ.copy()
for key in ('NORTHLIGHT_M2_PARALLEL', 'NORTHLIGHT_M2_SORT', 'NORTHLIGHT_M2_PACK', 'NORTHLIGHT_CROWD_LIGHTS'):
    test_env.pop(key, None)
for mode in ('-O0', '-O2'):
    exe = fp.output_dir() / ('glue-lighting' + mode + '.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', mode,
                    '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                    str(fp.TESTS / 'glue_lighting_selection.cpp'), '-Wl,--image-base,0x100000',
                    '-o', str(exe)], env=fp.zig_env(), check=True)
    image = bytearray(exe.read_bytes())
    optional = struct.unpack_from('<I', image, 0x3c)[0] + 24
    flags = struct.unpack_from('<H', image, optional + 70)[0]
    struct.pack_into('<H', image, optional + 70, flags & ~0x40)
    exe.write_bytes(image)
    for cap in ('baseline', 'auto'):
        test_env['NORTHLIGHT_CPU_SIMD'] = cap
        subprocess.run([str(exe), str(client)], env=test_env, check=True, timeout=30)
assert hashlib.sha256(client.read_bytes()).hexdigest() == original_hash, 'local client EXE changed'
