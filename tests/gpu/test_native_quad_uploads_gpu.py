#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,d3d9,32bit
"""Check all RGBA bytes after overlapping, alpha-blended x86 D3D9 stream draws."""
import os
from pathlib import Path
import statistics
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
exe = out / 'native-quad-uploads.exe'
source = fp.TESTS / 'native_quad_uploads_gpu.cpp'
fp.build_fixture([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-O2', '-std=c++17',
                  '-UNDEBUG', '-Wno-microsoft-exception-spec', *fp.include_flags(),
                  str(source), '-luser32', '-o', str(exe)])
backend = Path(os.environ['SystemRoot']) / 'SysWOW64' / 'd3d9.dll'
result = subprocess.run([str(exe), str(backend)], cwd=out, check=True, timeout=90,
                        stdout=subprocess.PIPE, text=True)
print(result.stdout, end='')
rows = [dict(field.split('=') for field in line.split())
        for line in result.stdout.splitlines() if line.startswith('block=')]
assert len(rows) == 16 and 'PASS quad streams' in result.stdout
for joined in ('0', '1'):
    times = [float(row['submitUs']) for row in rows if row['joined'] == joined]
    assert len(times) == 8
    print(f'64 draws, joined={joined}, median submission {statistics.median(times):.3f} us')
