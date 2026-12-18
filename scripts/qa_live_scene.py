"""Check a saved in-game x86 QA scene and prepare it for native replay."""
import argparse
from pathlib import Path
import re
import struct

from run_northrend_baseline import (LOG, client_code_inputs, digest, load_json, log_lines,
                                    qa_archive, qa_previews, snapshot_inputs, world_cache_files, write_json)


def captured_maps(records, packets):
    # snapshot_inputs already validated the packet lengths, versions and CRCs.
    maps = set()
    for row, packet in zip(records, packets):
        if row['trigger'] != 2 or struct.unpack_from('<I', packet, 8)[0] < 4:
            continue
        copies, payload = struct.unpack_from('<II', packet, 24)
        offset = 40 + copies * 16 + payload + 16
        name = packet[offset:offset + 64].split(b'\0', 1)[0]
        if re.fullmatch(rb'[A-Za-z0-9_-]+', name):
            maps.add(name.decode('ascii'))
    return sorted(maps)


def cache_inputs(client, records, packets):
    paths = {path for world in captured_maps(records, packets)
             for path in world_cache_files(client, world, point_transmission=True)}
    return {path.as_posix(): digest(client / path) for path in sorted(paths)}


def check_window(seal, selection, records):
    # Older, launch-length traces only have a display receipt.
    if 'window_ms' not in seal:
        return
    first, last = seal.get('source_first'), seal.get('source_last')
    if (seal['window_ms'] != 15000 or type(first) is not int or type(last) is not int or
            not 0 <= first < last < 2**32 or selection['first_present'] != 0 or
            last - first != selection['last_present'] or
            seal.get('duration_ms') != selection['duration_ms'] or not 0 < selection['duration_ms'] <= 15000 or
            any(not 0 <= r['frame'] <= last - first for r in records)):
        raise ValueError('The rolling capture contains data outside the sealed Present interval')


def receipt(path, content):
    if path.exists():
        if load_json(path, limit=64 << 20) != content:
            raise ValueError(f'Existing {path.name} differs from this recording')
    else:
        write_json(path, content)


def prepare(run, backend, archive=False):
    run = run.resolve()
    client = run.parent.parent
    if run.parent.name != 'northlight-diagnostics' or not re.fullmatch(r'qa-[0-9]+-[0-9]+', run.name):
        raise ValueError('Select the original northlight-diagnostics/qa-PID-TICK folder')
    sides = list((run / 'snapshots').glob('capture-*'))
    if len(sides) != 1 or not sides[0].resolve().is_relative_to(run / 'snapshots'):
        raise ValueError('Expected exactly one snapshot session')
    side = sides[0]
    host = load_json(side / 'capture-host.json')
    trace = run / 'wow.trace'
    lines = log_lines(run / LOG)
    if (len(lines) != 1 or not lines[0].startswith('QA_SCENE saved ') or
            Path(host['trace_path']).resolve() != trace or host.get('authored_transport') or
            host['wrapper_sha256'] != digest(run / 'capture-wrapper.dll') or
            host['client_sha256'] != digest(client / 'Wow.exe') or
            host['renderer_sha256'] != digest(client / 'd3d9.dll')):
        raise ValueError('The live capture is incomplete or its runtime changed')
    _, proof = client_code_inputs(side, host, False, {})
    session, records, packets, _, _ = snapshot_inputs(side)
    if session != host['session'] or not 0 < trace.stat().st_size <= 16 << 30:
        raise ValueError('Unexpected QA session or trace size')
    selection = qa_previews(lines, records)
    seal = load_json(run / 'qa-seal.json')
    check_window(seal, selection, records)
    if (seal['trace_bytes'] != trace.stat().st_size or not re.fullmatch(r'[1-9]\d*x[1-9]\d*', seal['resolution'])
            or not 1 <= seal['msaa'] <= 16):
        raise ValueError('The trace or display mode differs from the in-game seal')
    output = {key: seal[key] for key in ('resolution', 'msaa')}
    inputs = {name: digest(run / name) for name in ('northlight-quality.ini', 'northlight-renderer.ini')}
    inputs['backend_d3d9.dll'] = digest(backend)
    inputs.update(cache_inputs(client, records, packets))
    for name in ('fogdata.bin', 'forever-atmosphere.bin', 'northlight-emission.bin',
                 'celestial-profiles.ini', 'shadow-range-profiles.ini'):
        if (client / name).is_file():
            inputs[name] = digest(client / name)
    inputs.update({'Wow.exe': host['client_sha256'], 'd3d9.dll': host['renderer_sha256']})
    receipt(run / 'baseline.json', {'format': 1, 'qa_scene': True, 'input_sha256': inputs, **output})
    report = {'format': 1, 'mode': 'capture', 'status': 'PASS', 'fps_eligible': False,
              'trace_join_validated': False, 'qa_boundary': 'sealed-present', 'qa_scene': selection,
              'sidecars': [side.relative_to(run).as_posix()],
              'runtime_inputs': {k: v for k, v in inputs.items() if not k.startswith('world-cache/')},
              'baseline_sha256': digest(run / 'baseline.json'), 'trace': {'sha256': digest(trace)},
              'wrapper_sha256': host['wrapper_sha256'], 'log_sha256': digest(run / LOG),
              'client_code_observation': proof, 'complete_snapshot_records': len(records),
              'observation': {'camera': None}}
    if 'window_ms' in seal:
        report['rolling_window_ms'] = seal['window_ms']
    receipt(run / 'validation.json', report)
    return qa_archive(run, run, run, side) if archive else run


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--capture', type=Path, required=True)
    parser.add_argument('--qa-backend', type=Path, required=True, help='Local x86 DXVK DLL for replay')
    parser.add_argument('--archive', action='store_true', help='Also create a portable QA zip next to the capture')
    options = parser.parse_args()
    print(prepare(options.capture, options.qa_backend, options.archive))
