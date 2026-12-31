#!/usr/bin/env python3
# northlight-test: requires=zig
"""Exercise both D3D11 cube array allocation paths with a deterministic failing device."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
for name, after in (
    ('shadows', '    // Per update,'),
    ('actor', '    void begin(ID3D11DeviceContext'),
):
    source = fp.src(f'd3d11_{name}.h').read_text(encoding='utf-8')
    start = source.index('    NorthlightResourceGrowth cubeGrowth;')
    (out / f'shadow_growth_{name}.inc').write_text(source[start:source.index(after, start)], encoding='utf-8')
exe = out / ('shadow-growth' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'core', fp.TESTS / 'd3d11_shadow_growth.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
