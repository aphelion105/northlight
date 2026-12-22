# northlight-test: requires=windows-gpu,zig,client
"""Paired production-bytecode regression and timestamp benchmark; no game."""
from pathlib import Path
import json
import os
import subprocess
import struct
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from historical_headers import git_bytes
from regenerate_integrated_perf_baseline import ENTRIES, FIXTURES, REFERENCE, compile_reference, sha


def frozen_pair(out):
    # The archived controls and this production build share the same register ABI.
    ref = '34891add9c17f57630eea70846d5a607e78449a3'

    def shader(name):
        return git_bytes('cat-file', 'blob', ref + ':shaders/' + name)

    metadata = json.loads((FIXTURES / 'integrated-baseline.json').read_text())
    manifest = json.loads(shader('world-shader-build.json'))
    assert sha(shader('world_effects.hlsl')) == metadata['optimized_source_sha256'] == manifest['source_sha256']
    assert sha(shader('auto_bump_normal.hlsl')) == metadata['bump_include_sha256'] == manifest['bump_include_sha256']
    hashes = json.loads((FIXTURES / 'performance-before-sha256.json').read_text())
    assert set(hashes) == {'perf-before-' + name + '.bin' for name in ENTRIES}
    base, optimized = out / 'baseline', out / 'archive'
    for folder in (base, optimized):
        folder.mkdir(exist_ok=True)
    for name in ENTRIES:
        filename = name + '.bin'
        before = (FIXTURES / ('perf-before-' + filename)).read_bytes()
        after = shader('compiled/' + filename)
        assert sha(before) == hashes['perf-before-' + filename], name
        assert sha(after) == manifest['shaders'][name]['sha256'] and before != after, name
        (base / filename).write_bytes(before)
        (optimized / filename).write_bytes(after)
    return base, optimized


out = fp.output_dir() / 'five-path-perf'
out.mkdir(parents=True, exist_ok=True)
archive = frozen_pair(out)
base = out / 'integrated'
current = compile_reference(base)
assert current == json.loads(REFERENCE.read_text()), 'Review the shader changes and rebuild the integrated reference.'
exe = out / 'five-path-perf.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                '-Wno-return-type', *fp.test_include_flags(), str(fp.TESTS/'five_path_perf_gpu.cpp'), '-luser32', '-o', str(exe)],
               env=fp.zig_env(), check=True)
# Enable >2 GiB for the 4K readback oracle only.
data = bytearray(exe.read_bytes()); coff = struct.unpack_from("<I", data, 0x3c)[0] + 22
struct.pack_into("<H", data, coff, struct.unpack_from("<H", data, coff)[0] | 0x20); exe.write_bytes(data)
backend = os.environ.get('NORTHLIGHT_TEST_D3D9', str(fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll'))
for label, pair in [('archived', archive), ('current', (base, fp.COMPILED))]:
    report = out / ('gpu.json' if label == 'current' else 'archived-gpu.json')
    subprocess.run([str(exe), *map(str, pair), backend, str(report)], cwd=out, check=True, timeout=180)
    rows = json.loads(report.read_text())
    assert len(rows) == 12
    assert {(row['shader'], row['scenario']) for row in rows} == {(s, i) for s in ENTRIES for i in range(4)}
    for row in rows:
        size = (3840, 2160) if row['shader'] == 'WorldComposite' else (1920, 1080)
        assert (row['width'], row['height']) == size, row
        assert row['failures'] == 0 and 0 <= row['max_error'] <= 1e-5, row
    print(f'PASS {label} 12 paired fog/composite GPU cases, pixel error <= 1e-5, timestamp medians saved')
