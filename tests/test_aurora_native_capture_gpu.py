# northlight-test: requires=windows-gpu,zig,client
"""Replay a complete fiord + moon capture. Never write into the recording."""
import argparse
import hashlib
import tempfile
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from windows_gpu_guard import processes

processes()
fp.use_source_modules()
from extract_signatures import fnv1a64, variants
from world_scene_builder import Assets, blp_mips


DEFAULT = Path(__file__).resolve().parents[1] / 'out/aurora-b-captures/session-18884-52095218-0'
SHADERS = {
    8: 'dfc16a4d7c5f75c352b8038bf4b5be5bd8f43f59b29313ed719398887e818731',
    18: '855200b65f4be0311b032877ec7fc0359fb6e631536fe9b00b584f04e94a5772',
}


FIXTURE = Path(__file__).parent / 'fixtures/aurora-d3d9-20261222.json'
HAL_FIXTURE = FIXTURE.with_name('aurora-hal-20261222.json')
FIELDS = ('primitive_count', 'first', 'min_index', 'num_vertices')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def buffers(assets, draw, model):
    # Reconstruct the client stream independently of the generated catalogue.
    # Each hash covers both original CPU uploads in native byte order.
    m2 = assets.read('environments\\stars\\' + model + '.m2')
    skin = assets.read('environments\\stars\\' + model + '00.skin')
    count, data = struct.unpack_from('<II', m2, 60)
    vertices, lookup, indices, ib, props, palette = struct.unpack_from('<6I', skin, 4)
    prim, first, minimum, size = draw['args']
    assert first + prim * 3 <= indices and minimum + size <= min(vertices, props)
    vb = bytearray()
    for k in range(minimum, minimum + size):
        index, = struct.unpack_from('<H', skin, lookup + 2*k)
        assert index < count
        begin = data + 48*index
        vb.extend(m2[begin:begin+16])
        vb.extend(skin[palette+4*k:palette+4*k+4])
        vb.extend(m2[begin+20:begin+48])
    start = ib + 2*first
    order = skin[start:start+6*prim]
    assert len(vb) == 48*size and len(order) == 6*prim
    assert digest(vb + order) == draw['buffers_sha256']
    return vb, order


def recording(directory):
    events = [json.loads(line) for line in (directory / 'aurora-native.jsonl').read_text().splitlines()]
    assert [r['event'] for r in events] == ['begin'] + ['draw'] * 7 + ['end']
    assert events[0]['gpu_readback'] is False and events[-1]['draws'] == 7
    rows = events[1:-1]
    assert [r['draw'] for r in rows] == list(range(7))
    return rows


def stage(assets, target, external, hal):
    raw = FIXTURE.read_bytes()
    assert digest(raw) == '44bcdad9d69717862cd0dd6aa645b09eaf469df3aa25b41cd77654ca29c1e579'
    reference = json.loads(raw)
    if hal:
        raw = HAL_FIXTURE.read_bytes()
        assert digest(raw) == '91452d8447354b0c425d1e8415fbcf1df006ee053eaff65d98a96f1d7b8fb90f'
        reference = json.loads(raw)
    # State 6 is MINFILTER, 5 is MAGFILTER. Both original samplers used
    # anisotropic minification. Only the HAL recording used linear magnification.
    mag = 2 if hal else 3
    for sampler in reference['samplers']:
        assert dict(sampler['states'])[6] == 3 and dict(sampler['states'])[5] == mag
    (target / 'mag-filter.bin').write_bytes(bytes([mag]))
    draws = reference['draws']
    assert len(draws) == 7 and len({tuple(d['args']) for d in draws}) == 7
    rows = recording(external) if external else None
    bls = assets.read(r'shaders\vertex\vs_3_0\Diffuse_T1_T2.bls')
    programs = {i: code for i, _, code in variants(bls) if i in SHADERS}
    assert {i: digest(code) for i, code in programs.items()} == SHADERS
    assert digest(programs[18]) == reference['vs_sha256']
    for i, code in programs.items():
        (target / f'program-{i}.bin').write_bytes(code)
    bls = assets.read(r'shaders\pixel\ps_3_0\combiners_mod_mod2x.bls')
    pixel = next(code for i, _, code in variants(bls) if i == 0)
    declaration = b''.join(struct.pack('<HH4B', *values) for values in reference['declaration'])
    assert digest(pixel) == reference['ps_sha256'] and digest(declaration) == reference['declaration_sha256']
    # The x86 control uses the historical rigid program. x64 must admit both
    # layouts in a single process, including the captured indexed program.
    vertex = programs[18 if fp.test_arch() == 'x64' else 8]
    if external:
        vertex = (external / 'aurora-0-vs.bin').read_bytes()
        assert vertex in programs.values()
        if hal:
            assert vertex == programs[18]
    shared = {'vs': vertex, 'ps': pixel, 'declaration': declaration}
    for kind, data in shared.items():
        (target / f'aurora-0-{kind}.bin').write_bytes(data)
    for i, name in enumerate(['auroralight_yg_b', 'auroramask_b_orange']):
        blob = assets.read('environments\\stars\\' + name + '.blp')
        level, _, _, start, size = next(m for m in blp_mips(blob) if m[1:3] == (32, 16))
        upload = blob[start:start+size]
        sampler = reference['samplers'][i]
        assert len(upload) == 512 and level == sampler['mip'] == 5
        assert fnv1a64(upload) == int(sampler['upload_hash'])
        (target / f'texture-upload-{i}.bin').write_bytes(upload)

    args = bytearray()
    bank = bytearray(4096)
    for i, draw in enumerate(draws):
        vb, ib = buffers(assets, draw, 'fiord' if i < 3 else 'fr_single_moon_105_529')
        args.extend(struct.pack('<4I', *draw['args']))
        for register, *values in draw['updates']:
            struct.pack_into('<4f', bank, register*16, *values)
        assert digest(bank) == draw['constants_sha256']
        constants = bank
        if external:
            row = rows[i]
            assert [row[k] for k in FIELDS] == draw['args']
            assert (row['type'], row['topology'], row['base_vertex']) == (1, 4, 0)
            assert row['vs'] and row['ps'] and row['vs_constants'] and row['ps_constants']
            assert row['render_states'] == reference['render_states']
            assert row['samplers'] == reference['samplers']
            stream, = row['streams']
            assert (stream['slot'], stream['offset'], stream['stride']) == (0, 0, 48)
            assert stream['first_vertex'] == row['min_index'] and stream['bytes'] == 48 * row['num_vertices']
            for kind, data in shared.items():
                assert (external / f'aurora-{i}-{kind}.bin').read_bytes() == data
            for t in (0, 1):
                rgba = (external / f'aurora-{i}-texture-{t}.bin').read_bytes()
                assert digest(rgba) == reference[f'texture-{t}_sha256']
            if hal:
                assert stream['saved'] and row['indices_saved']
            if stream['saved']:
                assert (external / f'aurora-{i}-vb-0.bin').read_bytes() == vb
            if row['indices_saved']:
                assert (external / f'aurora-{i}-ib.bin').read_bytes() == ib
            constants = (external / f'aurora-{i}-vs-constants.bin').read_bytes()
            assert len(constants) == len(bank)
        for kind, data in [('vb-0', vb), ('ib', ib), ('vs-constants', constants)]:
            (target / f'aurora-{i}-{kind}.bin').write_bytes(data)
    (target / 'draw-args.bin').write_bytes(args)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--capture', type=Path, default=os.environ.get('NORTHLIGHT_AURORA_CAPTURE'))
parser.add_argument('--hal-capture', type=Path, default=os.environ.get('NORTHLIGHT_AURORA_HAL_CAPTURE'))
parser.add_argument('--scene', type=Path)
parser.add_argument('--depth', type=Path)
args = parser.parse_args()
assert bool(args.scene) == bool(args.depth)
out = fp.output_dir() / 'aurora-native-capture'
out.mkdir(parents=True, exist_ok=True)
exe = out / 'aurora-native-capture.exe'
run = subprocess.run([
    str(fp.zig()), 'c++', '-target', fp.zig_target(), '-O2', '-UNDEBUG', '-std=c++17',
    '-Wno-return-type', '-Wno-microsoft-exception-spec', *fp.test_include_flags(),
    str(fp.TESTS / 'aurora_native_capture_gpu.cpp'), '-luser32', '-o', str(exe),
], env=fp.zig_env(), capture_output=True, text=True)
(out / 'compile.log').write_text(run.stdout + run.stderr)
if run.returncode:
    print(run.stderr[-2000:], flush=True)
run.check_returncode()

recordings = [('portable', None, False)]
if fp.test_arch() == 'x64':
    recordings.append(('portable-hal', None, True))
if args.capture is not None or DEFAULT.is_dir():
    recordings.append(('recorded', (args.capture or DEFAULT).resolve(), False))
if args.hal_capture is not None:
    assert fp.test_arch() == 'x64'
    recordings.append(('recorded-hal', args.hal_capture.resolve(), True))
backends = [
    ('native', fp.system_d3d9()),
    ('dxvk2', fp.client_root() / 'renderer-backends/dxvk2/dxvk2_d3d9.dll'),
    ('dxvk3', fp.client_root() / 'renderer-backends/dxvk/dxvk_d3d9.dll'),
]
scene = [str(args.scene.resolve()), str(args.depth.resolve())] if args.scene else []
results = []
assets = Assets()
try:
    for label, external, hal in recordings:
        with tempfile.TemporaryDirectory(dir=out) as temp:
            stage(assets, Path(temp), external, hal)
            for name, backend in backends:
                folder = out / label / name
                folder.mkdir(parents=True, exist_ok=True)
                run = subprocess.run([str(exe), str(backend), temp, *scene], cwd=folder, capture_output=True,
                                     text=True, timeout=90, env=dict(os.environ, DXVK_LOG_PATH=str(folder),
                                                                    DISABLE_VULKAN_OBS_CAPTURE='1'))
                (folder / 'run.log').write_text(run.stdout + run.stderr)
                print(label, name, run.returncode, run.stdout + run.stderr, flush=True)
                run.check_returncode()
                n = 2220 if fp.test_arch() == 'x64' else 0
                assert f'AURORA_GEOMETRY_PASS vertices=6888 nonzeroIndices={n} ' in run.stdout
                assert f'AURORA_FILTER_PASS mag={2 if hal else 3} mismatchesRejected=10 ' in run.stdout
                assert 'AURORA_PIXEL_PASS cases=1152 ' in run.stdout
                assert 'AURORA_NATIVE_CAPTURE_PASS draws=7 families=2 ' in run.stdout
                if not external:
                    # The exact indexed capture and the rigid control must stay distinct.
                    mean = float(re.search(r'greenHemisphereMean=(\S+)', run.stdout)[1])
                    # With the HAL constant banks and the original equal-filter
                    # state the pre-fix reader produced .299659759 on all backends.
                    expected = .299659759 if hal else .299668461 if n else .279004782
                    assert abs(mean - expected) < 1e-6
                results.append(dict(source=label, backend=name, result=run.stdout))
finally:
    assets.close()
(out / 'validation.json').write_text(json.dumps(results, indent=2))
