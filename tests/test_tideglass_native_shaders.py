#!/usr/bin/env python3
# northlight-test:
"""Verify the shipped Tideglass programs used by Quality on a 4096-slot D3D9 device."""
import hashlib
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scripts import tideglass_source
from scripts.shaders.shader_compiler import DLL_SHA256


manifest = tideglass_source.verify()
for name, record in manifest['shaders'].items():
    for path, digest in record['dependencies'].items():
        assert manifest['files'][path] == digest, (name, path)
    for path, digest in record.get('shared_inputs', {}).items():
        assert hashlib.sha256((tideglass_source.ROOT.parent / path).read_bytes()).hexdigest() == digest, (name, path)
assert 'src/water/tideglass_shore_swash.hlsli' in manifest['shaders']['ps_shore_swash']['shared_inputs']

# The shared underwater programs read the noise table on s14 and the far
# shadow on s15. The separate foam pass keeps its original sine.
for name, samplers in (('ps_surface_depth_scalar', 2), ('ps_puddle_host', 16),
                       ('ps_caustic_bounce', 16), ('ps_caustic_visibility', 6),
                       ('ps_water', 16), ('ps_water_fine', 16), ('ps_shore_swash', 16),
                       ('ps_water_moments', 16), ('ps_water_moments_fine', 16),
                       ('ps_surface_detail', 16), ('ps_underwater_foam', 15),
                       ('ps_underwater_scenery', 16), ('ps_underwater_shared', 16)):
    record = manifest['shaders'][name]
    assert record['target'] == 'ps_3_0' and record['compiler_sha256'] == DLL_SHA256
    header = (tideglass_source.ROOT / 'generated' / f'{name}.h').read_text()
    words = [int(value, 16) for value in re.findall(r'0x[0-9A-Fa-f]+', header)]
    assert words[0] == 0xffff0300 and words[-1] == 0xffff, name
    binary = struct.pack(f'<{len(words)}I', *words)
    assert hashlib.sha256(binary).hexdigest() == record['sha256'], name
    descriptor = re.search(r'D3DPS_VERSION\(3, 0\), (\d+), (\d+), (\d+)', header)
    temps, stages, slots = map(int, descriptor.groups())
    assert 0 < temps <= 32 and stages == samplers and 0 < slots <= 4096, name
    print(f'{name} uses {slots} slots, {temps} temporaries and {stages} sampler registers')
