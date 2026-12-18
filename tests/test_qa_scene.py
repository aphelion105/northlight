#!/usr/bin/env python3
# northlight-test:
"""Check the QA scene mark and relocatable archive inputs."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from collections import deque
import hashlib
import struct
from io import BytesIO
from zipfile import ZipFile
import northlight_paths as fp

sys.path.insert(0, str(fp.SCRIPTS))
from run_northrend_baseline import LOG, qa_archive, qa_selection
from qa_live_scene import cache_inputs, check_window
from qa_d3d9_replay import dxvk_runtime, trace_window
from qa_api_replay import present_window
from qa_vulkan import BLOCK_HEADER, FILE_HEADER, FRAME_MARKER, frame_markers, recent_samples


mark = 'QA_SCENE saved first=47 last=468 durationMs=15018'
assert qa_selection(['WORLD camera']) is None
assert qa_selection([mark]) == {'first_present': 47, 'last_present': 468, 'duration_ms': 15018}
for rows in ([mark, mark], [mark.replace('last=468', 'last=47')], [mark.split(' durationMs=')[0]]):
    try:
        qa_selection(rows)
    except ValueError:
        pass
    else:
        raise AssertionError(f'Accepted malformed QA scene mark: {rows}')

root = fp.output_dir() / 'stage'
client = root / 'client'
run = root / 'scene.1'
sidecar = run / 'snapshots/capture-123'
client.mkdir(parents=True)
sidecar.mkdir(parents=True)
for parent, names in ((root, ('baseline.json', 'northlight-renderer.ini')),
                      (client, ('northlight-quality.ini', 'Wow.exe')),
                      (run, ('validation.json', 'wow.trace', LOG, 'capture-wrapper.dll')),
                      (sidecar, ('capture.journal.jsonl',))):
    for name in names:
        (parent / name).write_text(name, encoding='ascii')
archive = qa_archive(run, root, client, sidecar)
assert archive.name == 'scene.1.zip'
with ZipFile(archive) as package:
    assert set(package.namelist()) == {'baseline.json', 'northlight-renderer.ini', 'northlight-quality.ini',
                                     'validation.json', 'wow.trace', LOG, 'capture-wrapper.dll',
                                     'snapshots/capture-123/capture.journal.jsonl'}
    assert package.testzip() is None

# A long session must export only the last window with local ordinals.
seal = dict(window_ms=15000, source_first=99000, source_last=100799, duration_ms=14992)
selected = dict(first_present=0, last_present=1799, duration_ms=14992)
packets = [dict(frame=0), dict(frame=1799)]
check_window(seal, selected, packets)
for bad, interval, rows in (
        (dict(seal, duration_ms=15001), dict(selected, duration_ms=15001), packets),
        (dict(seal, source_first=0), selected, packets),
        (seal, dict(selected, first_present=1), packets),
        (seal, selected, packets + [dict(frame=1800)])):
    try:
        check_window(bad, interval, rows)
    except ValueError:
        pass
    else:
        raise AssertionError('Invalid rolling window was accepted')

# A live replay needs the same placed lamps and blockers as the captured map.
def world_packet(name, version=4):
    header = bytearray(40)
    struct.pack_into('<I', header, 8, version)
    struct.pack_into('<II', header, 24, 2, 13)
    return bytes(header) + bytes(2 * 16 + 13 + 16) + name.ljust(64, b'\0')


model = b'X' * 32
tile = b'FGS3' + bytes(8) + model + bytes(84)
inputs = {'lights/Azeroth.fgl': b'lamps', 'Azeroth/32_32.fg3': tile,
          f'models/{model.hex()}.fgs': b'fixture',
          'lights/point-transmission/Azeroth/32_32.fg3': tile,
          f'lights/point-transmission/models/{model.hex()}.fgs': b'glass'}
for name, data in {**inputs, 'lights/Other.fgl': b'unrelated'}.items():
    path = client / 'world-cache' / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
packets = [world_packet(b'Azeroth'), world_packet(b'Azeroth'), world_packet(b'Other', 3),
           world_packet(b'../Other'), world_packet(b'\xff'), world_packet(b'Other')]
assert cache_inputs(client, [{'trigger': 2}] * 5 + [{'trigger': 1}], packets) == {
    'world-cache/' + name: hashlib.sha256(data).hexdigest() for name, data in inputs.items()}

lines = [line for frame in range(3) for line in (
    f'{2*frame+10} @1 D3DPERF_SetMarker(col = 0, wszName = L"NLQA1;present={frame}")',
    f'{2*frame+11} @1 IDirect3DDevice9::Present(this = 0x14815be0000) = D3D_OK')]
lines.append('16 @1 IDirect3DDevice9::Present(this = 0x14815be0000) = D3D_OK')
assert trace_window(lines, 0, 2) == {'preview_calls': {'0': 11, '1': 13, '2': 15}, 'last_boundary_call': 16}
try:
    trace_window(lines[:2] + lines[4:], 0, 2)
except ValueError:
    pass
else:
    raise AssertionError('Accepted a missing x64 QA Present')

profile = ('info:  Effective configuration:\ninfo:    d3d9.customVendorId = 1002\n'
           'info:  Vulkan: 1.4\ninfo:  Creating device:\ninfo:  NVIDIA GeForce RTX 4090:\n')
assert dxvk_runtime(profile) == {'device': 'NVIDIA GeForce RTX 4090', 'options': {'d3d9.customVendorId': '1002'}}

header = FILE_HEADER.pack(b'GFXR', 0, 1, 0)
blocks = [BLOCK_HEADER.pack(12, 1) + FRAME_MARKER.pack(2, frame) for frame in (1, 2, 3)]
capture_data = header + b''.join(blocks)
with BytesIO(capture_data) as stream:
    offset, last = frame_markers(stream, len(capture_data) - 2)
    assert offset == len(capture_data) - len(blocks[-1]) and last == 2
    assert frame_markers(stream, len(capture_data), offset, last) == (len(capture_data), 3)
samples = deque((frame, frame * 1_000_000_000) for frame in range(1, 21))
assert recent_samples(samples, 20_000_000_000) == ((5, 5_000_000_000), (20, 20_000_000_000))
stalled = deque((frame, tick * 1_000_000_000) for frame, tick in [(1, 3), (2, 11), (3, 20)])
assert recent_samples(stalled, 20_000_000_000) == ((2, 11_000_000_000), (3, 20_000_000_000))
assert present_window(list(range(1, 21)), list(range(101, 121)), 20, 1) == {
    'first_present': 5, 'last_present': 20, 'duration_ms': 15_000, 'preview_calls': [105, 112, 120]}
try:
    present_window([1, 2, 3], [101, 102], 3, 1)
except ValueError:
    pass
else:
    raise AssertionError('Paired unequal ETW and API frame sequences')
print('PASS QA scene mark and archive')
