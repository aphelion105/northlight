#!/usr/bin/env python3
"""Join a closed outer D3D9 trace to its exact native snapshot packets.

This produces a private NLJOIN1 import plan, never a scene/FPS acceptance claim.
The official parser supplies dispatch order; nested markers precede their Draw
even though their numeric call IDs are larger. No pointer substitution occurs.
"""
import argparse
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import zlib
import subprocess
import threading

from prepare_native_scene import digest, inspect_snapshot, pe32, tool_runtime, unique_object

HEADER_BYTES, RECORD_BYTES, MAX_RECORDS = 256, 80, 20000
MAX_TOTAL = 256 << 20
# The 128-player Dalaran trace exceeds 512 MiB and 2.5M filtered calls.
MAX_DUMP_BYTES, MAX_TRACE_CALLS = 768 << 20, 3_500_000
CALL = re.compile(r'^(\d+)\s+@([0-9a-fA-F]+)\s+(\w+(?:::\w+)?)\((.*)$')
MARKER = re.compile(r'NLSNAP1;session=([A-Za-z0-9-]{1,64});record=(\d+);device=([0-9a-f]+);frame=(\d+);epoch=(\d+);thread=(\d+);trigger=([1234]);draw=(\d+);bytes=(\d+);crc=([0-9a-f]{8})')
TEXTURE_WITNESS = re.compile(r'col = (?:0x4e4c0002|1313603586), wszName = L?"NLTEX1;([0-9a-f]{8});([0-9a-f]{8})"\)')
DRAW_APIS = {name: number for number, name in enumerate(('DrawPrimitive', 'DrawIndexedPrimitive', 'DrawPrimitiveUP', 'DrawIndexedPrimitiveUP'), 1)}
TEXTURE_OUTPUTS = {'CreateTexture': 'ppTexture', 'CreateCubeTexture': 'ppCubeTexture',
                   'CreateVolumeTexture': 'ppVolumeTexture'}
# The official parser still walks the whole trace. Keep every call whose name
# join() inspects, including the Ex and extra swap-chain refusal paths. This
# avoids dumping large shader constants and texture upload calls to text.
JOIN_CALLS = ('^(Direct3DCreate9(Ex)?|D3DPERF_SetMarker|IDirect3D9::.*|'
              'IDirect3DDevice9::(' + '|'.join((*DRAW_APIS, *TEXTURE_OUTPUTS)) + '|Reset|Present|Release|CreateAdditionalSwapChain)|'
              'IDirect3DSwapChain9::(Present|Reset|Release))$|Ex::')
PROBE_FACTORY_CALLS = ('IDirect3D9::CheckDeviceMultiSampleType', 'IDirect3D9::CheckDeviceFormat',
                       'IDirect3D9::EnumAdapterModes', 'IDirect3D9::GetAdapterModeCount')


def load_json(path, limit=65536):
    if not 0 < path.stat().st_size <= limit:
        raise ValueError(f'Invalid metadata size: {path}')
    return json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=unique_object)


def calls(path, max_calls=MAX_TRACE_CALLS):
    """Stream an official dump, keeping its parser dispatch order unchanged."""
    current, seen = None, set()
    with path.open(encoding='utf-8', errors='strict') as source:
        for line in source:
            match = CALL.match(line.rstrip('\n'))
            if match:
                if current:
                    if ' // incomplete' in current['text']:
                        raise ValueError('Incomplete call in the original trace')
                    yield current
                number = int(match[1])
                if number > 0xffffffff or number in seen:
                    raise ValueError('Out-of-range or repeated original call ID')
                if len(seen) >= max_calls:
                    raise ValueError('Trace call count exceeds the explicit parser capacity')
                seen.add(number)
                current = {'call': number, 'thread': int(match[2], 16), 'name': match[3], 'text': match[4]}
            elif line.strip():
                if current is None and re.fullmatch(r'// [A-Za-z0-9_.-]+ = "(?:[^"\\\r\n]|\\.)*"\s*', line):
                    continue # Official parser properties precede all calls.
                if not current or re.match(r'^\d+\s+@', line):
                    raise ValueError('Unexpected official dump record')
                current['text'] += '\n' + line.rstrip('\n')
        if current:
            if ' // incomplete' in current['text']:
                raise ValueError('Incomplete final call')
            yield current


def dump_trace(command, output, env):
    """Bound both official CLI streams while preserving failed/truncated evidence."""
    failure = []
    with subprocess.Popen(command, cwd=output, env=env, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
        def copy(stream, name, limit):
            try:
                total = 0
                with (output / name).open('xb') as target:
                    for block in iter(lambda: stream.read(65536), b''):
                        if total + len(block) > limit:
                            failure.append(name + ' exceeds explicit byte capacity')
                            child.kill(); return
                        target.write(block); total += len(block)
            except Exception as error:
                failure.append(str(error)); child.kill()
        workers = [threading.Thread(target=copy, args=pair) for pair in
                   ((child.stdout, 'trace.dump', MAX_DUMP_BYTES), (child.stderr, 'dump.stderr', 1 << 20))]
        for worker in workers:
            worker.start()
        try:
            code = child.wait(timeout=300)
        except subprocess.TimeoutExpired:
            failure.append('Official parser timeout'); child.kill(); code = child.wait()
        finally:
            for worker in workers:
                worker.join()
    if failure:
        raise ValueError('; '.join(failure))
    return code


def pointer(text, field):
    match = re.search(r'\b' + re.escape(field) + r' = (?:&)?(0x[0-9a-fA-F]+|NULL)(?=[,\)])', text)
    if not match:
        raise ValueError(f'Missing exact pointer argument: {field}')
    value = 0 if match[1] == 'NULL' else int(match[1], 16)
    if not 0 < value <= 0xffffffff:
        raise ValueError(f'Invalid x86 pointer argument: {field}')
    return value


def result(text, allowed=('D3D_OK', 'S_OK')):
    match = re.search(r'\) = ([^\s]+)\s*$', text)
    if not match or match[1] not in allowed:
        raise ValueError('Unsupported or failed captured API result')
    return match[1]


def packet_reads(data):
    grouped = defaultdict(list)
    offset = 40
    for _ in range(struct.unpack_from('<I', data, 24)[0]):
        address, size, flags = struct.unpack_from('<QII', data, offset)
        offset += 16
        grouped[address, size].append(data[offset:offset + size] if flags else None)
        if flags:
            offset += size
    return grouped


def code_observation(data):
    """Validate bounded proof framing; C++ also verifies each span against PE bytes."""
    if not 52 <= len(data) <= 67636 or data[:8] != b'NLCODE1\0':
        raise ValueError('Invalid client code proof framing')
    version, total, count, payload, observations, prefix, reserved_a, reserved_b = struct.unpack_from('<4I2Q2I', data, 8)
    if (version != 1 or total != len(data) or not 1 <= count <= 128 or not 1 <= payload <= 65536 or
            observations < count or prefix or reserved_a or reserved_b or
            len(data) != 48 + count * 16 + payload + 4 or
            struct.unpack_from('<I', data, len(data) - 4)[0] != zlib.crc32(data[:-4])):
        raise ValueError('Invalid client code proof header/checksum')
    keys, size_sum, observed_sum = set(), 0, 0
    for index in range(count):
        address, size, seen = struct.unpack_from('<QII', data, 48 + index * 16)
        if not 0x400000 <= address <= 0xffffffff or not 1 <= size <= 512 or size > 0x100000000 - address or not seen or (address, size) in keys:
            raise ValueError('Invalid client code proof span')
        keys.add((address, size)); size_sum += size; observed_sum += seen
    if size_sum != payload or observed_sum != observations:
        raise ValueError('Client code proof counters differ')
    return {'spans': count, 'observations': observations, 'payload_bytes': payload}


def client_code_inputs(root, host, authored, inputs):
    policy = host.get('client_code_policy')
    if policy is None and authored:
        return b'', None
    if policy != 'strict-per-read':
        raise ValueError('Genuine capture requires observed client code correspondence')
    status_path, proof_path = root / 'client-code-status.json', root / 'client-code.nlcode'
    status = load_json(status_path)
    if (status.get('format') != 1 or status.get('session') != host.get('session') or
            status.get('policy') != policy or status.get('complete') is not True or
            status.get('prefix_calls') != 0 or status.get('fps_eligible') is not False):
        raise ValueError('Incomplete client code correspondence')
    if not 52 <= proof_path.stat().st_size <= 67636:
        raise ValueError('Client code proof exceeds bounded framing')
    data = proof_path.read_bytes()
    if len(data) != status.get('bytes') or hashlib.sha256(data).hexdigest() != status.get('sha256'):
        raise ValueError('Client code proof identity differs')
    summary = code_observation(data)
    inputs[str(status_path)] = digest(status_path); inputs[str(proof_path)] = digest(proof_path)
    return data, summary


def native_resource_identities(data):
    """Collect only typed native texture-identity reads, preserving per-key FIFO.

    Known failed reads retain their captured meaning. Missing reads are not
    failures we may invent. The host must resolve every collected identity
    through its actual trace object table before dispatching the matching Draw.
    """
    grouped, cursor, identities = packet_reads(data), defaultdict(int), set()

    def read(address, size):
        key = address, size
        at = cursor[key]
        if key not in grouped or at >= len(grouped[key]):
            raise ValueError('Typed native identity read is missing from the packet')
        cursor[key] += 1
        return grouped[key][at]

    def integer(address):
        value = read(address, 4)
        return struct.unpack('<I', value)[0] if value is not None else None

    def valid(value, tail):
        return 0x10000 <= value <= 0xffffffff - tail and value % 4 == 0

    def identity(address):
        handle = integer(address)
        if handle is None or handle == 0:
            return handle == 0
        if not valid(handle, 0x60):
            raise ValueError('Invalid typed texture handle pointer')
        fields = read(handle + 0x20, 0x40)
        if fields is None:
            return False
        gx, variant = struct.unpack_from('<I', fields, 0x24)[0], struct.unpack_from('<I', fields, 0x3c)[0]
        if fields[8] & 4 and variant:
            if not valid(variant, 0x1c):
                raise ValueError('Invalid typed texture variant pointer')
            gx = integer(variant + 0x18)
            if gx is None:
                return False
        if not gx:
            return True
        if not valid(gx, 0x3c):
            raise ValueError('Invalid typed texture GX pointer')
        opaque = integer(gx + 0x38)
        if opaque:
            if not valid(opaque, 4):
                raise ValueError('Invalid typed native texture identity')
            identities.add(opaque)
            if len(identities) > 10:
                raise ValueError('Typed resource identity capacity exceeded')
        return opaque is not None

    for body in (0xd38e28, 0xd38e48, 0xd38e68):
        if identity(body + 0x10):
            identity(body + 0x10)
    for record, expected in ((0xd38ea8, 0xd38e28), (0xd38f58, 0xd38e48)):
        link = integer(record + 0xa8)
        if link == expected and identity(record + 0x1c) and identity(record + 0x1c):
            integer(record + 0xa8)
    return sorted(identities)


def admit_no_resource_aliases(data):
    """Compatibility guard for tests/hosts that deliberately admit no aliases."""
    if native_resource_identities(data):
        raise ValueError('Nonzero native texture identity needs a typed resource alias bridge')


def snapshot_inputs(root):
    status = load_json(root / 'native-capture-status.json')
    if (status.get('format') != 1 or status.get('kind') != 'native-snapshot-capture-status' or
            status.get('capture_layer') != 'above-northlight' or status.get('diagnostic') is not True or
            status.get('fps_eligible') is not False or status.get('trace_join_validated') is not False or
            any(status.get(k) is not True for k in ('started', 'finished', 'complete')) or
            status.get('pending') is not False or status.get('failures') != 0 or status.get('sink_failures') != 0):
        raise ValueError('Capture status is absent, incomplete or ineligible')
    count = status.get('accepted')
    if type(count) is not int or not 0 < count <= MAX_RECORDS or status.get('marked') != count or status.get('retired') != count:
        raise ValueError('Capture/archive/marker counts differ')
    session = status.get('session')
    if not isinstance(session, str) or not re.fullmatch(r'[A-Za-z0-9-]{1,64}', session):
        raise ValueError('Invalid capture session')
    journal_path = root / 'capture.journal.jsonl'
    if not 0 < journal_path.stat().st_size <= (MAX_RECORDS + 2) * 512:
        raise ValueError('Capture journal exceeds bounded capacity')
    journal = [json.loads(line, object_pairs_hook=unique_object) for line in journal_path.read_text(encoding='utf-8').splitlines()]
    if len(journal) != count + 2 or journal[0] != {'format': 1, 'kind': 'snapshot-journal', 'session': session, 'trace_join_validated': False}:
        raise ValueError('Journal session/header/count differs')
    if journal[-1] != {'writer_drained': True, 'accepted': count, 'retired': count, 'failures': 0, 'trace_join_validated': False}:
        raise ValueError('Journal was not cleanly drained')
    packets, identities, hashes = [], [], {str(root / 'native-capture-status.json'): digest(root / 'native-capture-status.json'), str(journal_path): digest(journal_path)}
    physical, total = set(), 0
    for number, row in enumerate(journal[1:-1]):
        if row.get('record') != number or row.get('path') != f'{number:06d}.nlsnap' or row.get('frame_domain') != 'stream-producer':
            raise ValueError('Journal record ordering/path/frame domain differs')
        path = (root / row['path']).resolve()
        if path.parent != root or not path.is_file():
            raise ValueError('Snapshot must be a regular file within this capture')
        stat = path.stat(); identity = stat.st_dev, stat.st_ino
        if identity in physical:
            raise ValueError('Snapshot physical file alias')
        physical.add(identity)
        metadata, data = inspect_snapshot(path), path.read_bytes()
        if (metadata['draw_ordinal'] != row.get('draw_ordinal') or metadata['trigger_kind'] != row.get('trigger') or
                len(data) != row.get('bytes') or struct.unpack_from('<I', data, len(data) - 4)[0] != row.get('archive_crc32')):
            raise ValueError('Archive/journal provenance differs')
        identities.append(native_resource_identities(data))
        total += len(data)
        if total > MAX_TOTAL:
            raise ValueError('Snapshot packet budget exceeded')
        hashes[str(path)] = metadata['sha256']; packets.append(data)
    return session, journal[1:-1], packets, hashes, identities


def live_rows(rows):
    # The stock Windows client may query caps on a short-lived first factory
    # before it creates the rendering factory. It never creates a device on it.
    from itertools import islice
    rows = iter(rows)
    prefix = list(islice(rows, 6))
    if (len(prefix) == 6 and [row['name'] for row in prefix] == [
            'Direct3DCreate9', 'IDirect3D9::QueryInterface', 'IDirect3D9::Release',
            'IDirect3D9::GetDeviceCaps', 'IDirect3D9::Release', 'Direct3DCreate9']):
        identity = re.fullmatch(r'SDKVersion = 32\) = (0x[0-9a-fA-F]+)', prefix[0]['text'])
        if (not identity or not 0 < int(identity[1], 16) <= 0xffffffff or
                any(row['call'] != index or row['thread'] != prefix[5]['thread'] for index, row in enumerate(prefix)) or
                any(pointer(row['text'], 'this') != int(identity[1], 16) for row in prefix[1:5]) or
                pointer(prefix[1]['text'], 'ppvObj') != int(identity[1], 16) or
                ', riid = IID_IUnknown, ' not in prefix[1]['text'] or not prefix[1]['text'].endswith(') = S_OK') or
                not prefix[2]['text'].endswith(') = 1') or not prefix[3]['text'].endswith(') = D3D_OK') or
                not prefix[4]['text'].endswith(') = 0')):
            raise ValueError('Unbalanced initial QA capability probe')
        prefix = prefix[5:]
    yield from prefix
    yield from rows


def join(rows, session, journal, present_frames=(), checkpoint_frames=(), *, sealed_present=None, rolling=False):
    terminal_present = None
    factory = device = None
    factory_call = create_call = final_release = None
    trace_thread = os_thread = None
    draws = presents = resets = used = 0
    requested_presents = set(present_frames)
    requested_checkpoints = set(checkpoint_frames)
    requested_world = requested_presents | requested_checkpoints
    present_calls = {}
    checkpoints = {}
    epoch_first_present = 0
    present_epoch = None
    present_epoch_first = None
    world_epochs = {}
    pending = None
    records, trigger_seen = [], set()
    probe_factory = None
    probe_used = False
    probe_identity = 0
    last_texture = texture_witnesses = 0
    for row in (live_rows(rows) if sealed_present is not None else rows):
        name, text, call, thread = row['name'], row['text'], row['call'], row['thread']
        terminal_present = None
        previous_texture, last_texture = last_texture, 0
        if 'Ex::' in name or name in ('Direct3DCreate9Ex', 'IDirect3DDevice9::CreateAdditionalSwapChain'):
            raise ValueError('Ex/multiple swap chains are outside the validated import protocol')
        if name == 'Direct3DCreate9':
            match = re.search(r'\) = (0x[0-9a-fA-F]+)\s*$', text)
            if not match or not 0 < int(match[1], 16) <= 0xffffffff:
                raise ValueError('Invalid factory return identity')
            key = int(match[1], 16)
            if factory is None:
                factory, factory_call, trace_thread = key, call, thread
            elif device is None or draws or pending or probe_used or thread != trace_thread or key in (factory, device):
                raise ValueError('Unexpected extra factory outside the startup capability probe')
            else:
                probe_factory = key
                probe_used = True
        elif name == 'IDirect3D9::CreateDevice':
            if device is not None or factory is None or pointer(text, 'this') != factory or thread != trace_thread:
                raise ValueError('Unmatched or multiple device creation')
            result(text); device = pointer(text, 'ppReturnedDeviceInterface'); create_call = call
        elif name.startswith('IDirect3D9::') and probe_factory is not None and pointer(text, 'this') == probe_factory:
            if draws or thread != trace_thread:
                raise ValueError('Auxiliary factory outlived the startup capability probe')
            if probe_identity == 1:
                if name != 'IDirect3D9::Release' or not text.endswith(') = 1'):
                    raise ValueError('Startup probe did not balance its IUnknown reference')
                probe_identity = 2
            elif name == 'IDirect3D9::QueryInterface' and not probe_identity:
                if (', riid = IID_IUnknown, ' not in text or not text.endswith(') = S_OK') or
                        pointer(text, 'ppvObj') != probe_factory):
                    raise ValueError('Startup probe queried an unexpected COM identity')
                probe_identity = 1
            elif name == 'IDirect3D9::Release' and text.endswith(') = 0'):
                probe_factory = None
            elif name not in PROBE_FACTORY_CALLS:
                raise ValueError(f'Unsupported startup capability probe call {name} at {call}')
        elif name == 'D3DPERF_SetMarker' and 'NLTEX1;' in text:
            match = TEXTURE_WITNESS.fullmatch(text)
            if (not match or thread != trace_thread or pending or final_release is not None or not previous_texture or
                    not 0 < int(match[1], 16) or int(match[1], 16) & 3 or int(match[2], 16) != previous_texture):
                raise ValueError(f'Texture witness has no matching texture creation at call {call}')
            texture_witnesses += 1
        elif name == 'D3DPERF_SetMarker' and 'NLSNAP1' in text:
            if pending is not None or device is None or final_release is not None or used >= len(journal):
                raise ValueError('Marker has no unique live target Draw')
            match = re.fullmatch(r'col = (?:0x4e4c0001|' + str(0x4e4c0001) + r'), wszName = L?"(' + MARKER.pattern + r')"\)', text)
            if not match:
                raise ValueError('Malformed NLSNAP1 marker/color')
            values = MARKER.fullmatch(match[1]).groups()
            marker_session = values[0]
            numbers = [int(v, 16 if i in (1, 8) else 10) for i, v in enumerate(values[1:])]
            # record, device, frame, epoch, OS thread, trigger, draw, bytes, CRC
            number, key, frame, epoch, source_tid, trigger, draw, size, crc = numbers
            expected = journal[used]
            actual = {'record': number, 'device_key': key, 'frame': frame, 'epoch': epoch, 'thread': source_tid,
                      'trigger': trigger, 'draw_ordinal': draw, 'bytes': size, 'archive_crc32': crc}
            if marker_session != session or any(expected.get(k) != v for k, v in actual.items()) or number != used or key != device:
                raise ValueError('Marker/journal/device association differs')
            if (thread != trace_thread or frame != presents or epoch != resets or not 0 < source_tid <= 0xffffffff or
                    not 0 <= epoch <= 0xffffffff or not 0 < draw <= 0xffffffffffffffff):
                raise ValueError('Marker thread/frame/reset provenance differs')
            if os_thread is None:
                os_thread = source_tid
            if source_tid != os_thread or (frame, trigger) in trigger_seen:
                raise ValueError('Producer identity changed or trigger repeated within a frame')
            trigger_seen.add((frame, trigger))
            if trigger == 2 and frame in requested_world:
                world_epochs[frame] = epoch
            pending = (call, key, draw, frame, epoch, trigger, source_tid, size, crc)
        elif name.startswith('IDirect3DDevice9::') or name.startswith('IDirect3DSwapChain9::'):
            method = name.split('::')[1]
            if method in TEXTURE_OUTPUTS:
                if name.startswith('IDirect3DDevice9::') and device is not None and thread == trace_thread and final_release is None:
                    if text.endswith(') = D3D_OK') and pointer(text, 'this') == device:
                        last_texture = pointer(text, TEXTURE_OUTPUTS[method])
                continue
            if method not in DRAW_APIS and method not in ('Reset', 'Present', 'Release'):
                continue
            receiver = pointer(text, 'this')
            if name.startswith('IDirect3DSwapChain9::'):
                if method == 'Present':
                    raise ValueError('Swap-chain Present needs an authenticated device association')
                continue
            if device is None or receiver != device or final_release is not None or thread != trace_thread:
                raise ValueError('Call does not belong to the admitted device/thread/lifetime')
            if method == 'Release':
                match = re.search(r'\) = (\d+)\s*$', text)
                if not match or not 0 <= int(match[1]) <= 0xffffffff:
                    raise ValueError('Invalid captured device Release count')
                value = match[1]
                if value == '0':
                    if pending:
                        raise ValueError('Device retired with an unconsumed marker')
                    final_release = call
            elif method == 'Present':
                result(text)
                if pending:
                    raise ValueError('Marker crossed a Present')
                if presents in requested_world and world_epochs.get(presents) != resets:
                    raise ValueError(f'Present {presents} has no authenticated World snapshot in its Reset epoch')
                if presents in requested_presents:
                    if present_epoch is not None and present_epoch != resets:
                        raise ValueError('Frame parity Presents cross a Reset boundary')
                    present_epoch = resets
                    present_epoch_first = epoch_first_present
                    present_calls[presents] = call
                if presents in requested_checkpoints:
                    checkpoints[presents] = dict(trace_call=call, epoch=resets, epoch_first_present=epoch_first_present)
                terminal_present = call
                presents += 1
            elif method == 'Reset':
                result(text)
                if pending:
                    raise ValueError('Marker crossed a Reset')
                resets += 1
                epoch_first_present = presents
            else:
                if probe_factory is not None:
                    raise ValueError('The startup capability probe factory must retire before the first draw')
                result(text); draws += 1
                if pending:
                    marker, key, draw, frame, epoch, trigger, source_tid, size, crc = pending
                    if draw != draws or marker <= call or (not used and draw != 1):
                        raise ValueError('Marker is not nested in its exact original Draw')
                    records.append((call, marker, key, draw, frame, epoch, trigger, thread, source_tid, size, crc, DRAW_APIS[method]))
                    used += 1; pending = None
                elif not used:
                    raise ValueError('Capture did not begin before the first Draw')
    if sealed_present is not None:
        # The game still owns its device. Never admit a truncated normal trace.
        # Legacy marks can lag by three streamed frames. Rolling exports use
        # the outer Present itself and cannot contain any additional frames.
        if (type(sealed_present) is not int or final_release is not None or terminal_present is None or
                not 0 <= sealed_present < presents <= sealed_present + (1 if rolling else 4)):
            raise ValueError('Live QA needs a complete terminal Present at the marked boundary')
        final_release = terminal_present
    if pending or probe_factory is not None or used != len(journal) or not used or final_release is None or not presents:
        raise ValueError('Trace/session is not complete through final device release')
    summary = {'factory_call': factory_call, 'create_call': create_call, 'factory': factory, 'device': device,
               'draws': draws, 'presents': presents, 'resets': resets, 'final_release': final_release,
               'trace_thread': trace_thread, 'os_thread': os_thread}
    if texture_witnesses:
        summary['texture_witnesses'] = texture_witnesses
    if requested_presents:
        if present_calls.keys() != requested_presents:
            raise ValueError('Frame parity requires every selected Present in the trace')
        summary['selected_presents'] = present_calls
        summary['selected_present_epoch'] = present_epoch
        summary['selected_epoch_first_present'] = present_epoch_first
    if requested_checkpoints:
        if checkpoints.keys() != requested_checkpoints:
            raise ValueError('World checkpoint Present is missing from the trace')
        summary['world_checkpoints'] = checkpoints
    return summary, records


def compile_plan(args):
    output = args.output.resolve()
    if output.exists():
        raise ValueError('Output must be new; prior evidence is immutable')
    root, trace, client, dll = (p.resolve() for p in (args.snapshot_dir, args.trace, args.client, args.stand_dll))
    tools = tool_runtime(args.tool_root)
    session, journal, packets, inputs, identities = snapshot_inputs(root)
    host_path = root / 'capture-host.json'; host = load_json(host_path)
    for path in (trace, client, dll):
        inputs[str(path)] = digest(path)
    inputs[str(host_path)] = digest(host_path); inputs.update(tools['files'])
    if host.get('session') != session or host.get('capture_layer') != 'above-northlight' or host.get('fps_eligible') is not False:
        raise ValueError('Capture host identity/session differs')
    authored = host.get('authored_transport', False)
    if type(authored) is not bool or authored != bool(getattr(args, 'allow_authored_transport', False)):
        raise ValueError('Authored transport requires an explicit matching compiler opt-in')
    wrapper = getattr(args, 'capture_wrapper', None)
    if wrapper is not None:
        wrapper = wrapper.resolve()
        pe32(wrapper)
        if authored or b'NORTHLIGHT_APITRACE_D3D9_TARGET\0' not in wrapper.read_bytes():
            raise ValueError('Private wrapper must use the dedicated real-game D3D9 target override')
        inputs[str(wrapper)] = digest(wrapper)
    expected_wrapper = wrapper or Path(tools['root']) / 'lib/wrappers/d3d9.dll'
    sealed_present = None
    portable_report = getattr(args, 'qa_capture_report', None)
    if portable_report is not None:
        portable_report = portable_report.resolve()
        receipt = load_json(portable_report)
        inputs[str(portable_report)] = digest(portable_report)
        package = portable_report.parent
        if (authored or not receipt.get('qa_scene') or receipt.get('mode') != 'capture' or receipt.get('status') != 'PASS' or
                receipt.get('trace', {}).get('sha256') != inputs[str(trace)] or trace != package / 'wow.trace' or
                not root.is_relative_to(package / 'snapshots') or receipt.get('sidecars') != [root.relative_to(package).as_posix()] or
                receipt.get('wrapper_sha256') != host.get('wrapper_sha256') or
                receipt.get('runtime_inputs', {}).get('d3d9.dll') != host.get('renderer_sha256') or
                receipt.get('runtime_inputs', {}).get('Wow.exe') != host.get('client_sha256')):
            raise ValueError('Relocated QA inputs differ from the closed capture receipt')
        if receipt.get('qa_boundary') == 'sealed-present':
            sealed_present = receipt['qa_scene']['last_present']
            if type(sealed_present) is not int:
                raise ValueError('Invalid QA seal')
    if (host.get('wrapper_sha256') != digest(expected_wrapper) or
            (portable_report is None and Path(host.get('trace_path', '')).resolve() != trace)):
        raise ValueError('Capture must identify the exact outer wrapper and trace')
    if authored:
        producer = Path(host.get('producer_exe_path', '')).resolve()
        if (not producer.is_file() or host.get('producer_exe_sha256') != digest(producer) or
                host.get('client_sha256') != host.get('producer_exe_sha256') or
                Path(host.get('client_path', '')).resolve() != producer or
                host.get('imported_client_pe_sha256') != inputs[str(client)] or
                Path(host.get('imported_client_pe_path', '')).resolve() != client):
            raise ValueError('Authored producer and imported data-only PE identities differ')
        pe32(producer); inputs[str(producer)] = digest(producer)
    elif (host.get('client_sha256') != inputs[str(client)] or
          (portable_report is None and Path(host.get('client_path', '')).resolve() != client)):
        raise ValueError('A real capture must identify the exact original client PE')
    code_proof, code_summary = client_code_inputs(root, host, authored, inputs)
    if not 64 <= client.stat().st_size <= 64 << 20 or not 0 < trace.stat().st_size <= 16 << 30:
        raise ValueError('Client or trace size exceeds the bounded protocol')
    pe32(client); pe32(dll)
    dll_data = dll.read_bytes()
    if b'NORTHLIGHT STAND REPLAY BUILD:' not in dll_data:
        raise ValueError('A dedicated import-only stand DLL is required')
    aliases_required = any(identities)
    if aliases_required and b'NorthlightStandAliases\0' not in dll_data:
        raise ValueError('The selected stand DLL has no typed alias admission capability')
    if code_proof and b'NorthlightStandCodeProof\0' not in dll_data:
        raise ValueError('The selected stand DLL has no client code proof capability')
    if any(Path(p) == output or Path(p).is_relative_to(output) for p in inputs) or output.is_relative_to(root):
        raise ValueError('Private output must not overlap capture/source inputs')
    output.mkdir(parents=True)
    command = [str(Path(tools['root']) / 'bin/apitrace.exe'), 'dump', '--color=never', '--thread-ids=true',
               '--multiline=false']
    if not authored:
        command.extend(['--verbose', '--grep=' + JOIN_CALLS])
    command.append(str(trace))
    report = {'format': 1, 'command': command, 'inputs': inputs, 'diagnostic': True, 'fps_eligible': False,
              'scene_ready': False, 'authored_transport_only': authored, 'typed_resource_aliases_required': aliases_required,
              'typed_resource_aliases_runtime_validated': False, 'record_resource_identities': identities,
              'client_code_proof_required': bool(code_proof), 'client_code_observation': code_summary,
              'client_code_runtime_validation_pending': bool(code_proof), 'join_calls_only': not authored, 'pass': False}
    try:
        env = os.environ.copy(); env['TEMP'] = env['TMP'] = str(output)
        code = dump_trace(command, output, env)
        report['dump_exit_code'] = code
        if code or (output / 'dump.stderr').read_bytes().strip():
            raise ValueError('Official parser failed or emitted a warning; evidence preserved')
        summary, records = join(calls(output / 'trace.dump'), session, journal, getattr(args, 'present_frame', ()),
                                getattr(args, 'checkpoint_frame', ()), sealed_present=sealed_present,
                                rolling=sealed_present is not None and receipt.get('rolling_window_ms') == 15000)
        paths = (str(dll).encode('utf-8'), str(trace).encode('utf-8'))
        if any(not 0 < len(p) <= 4096 for p in paths):
            raise ValueError('Import path length exceeds protocol')
        table, offset = bytearray(), 0
        for record, packet in zip(records, packets):
            target, marker, device, draw, frame, epoch, trigger, thread, os_tid, size, crc, api = record
            table += struct.pack('<5Q6IQ2I', target, marker, device, draw, frame, epoch, trigger, thread, os_tid, size, crc, offset, api, 0)
            offset += size
        payload = session.encode('ascii') + b''.join(paths) + client.read_bytes() + table + b''.join(packets) + code_proof
        header = bytearray(HEADER_BYTES); header[:8] = b'NLJOIN1\0'
        flags = 1 | (2 if aliases_required else 0) | (4 if authored else 0) | (8 if code_proof else 0) | (16 if sealed_present is not None else 0)
        struct.pack_into('<IIQ6IQ8Q2I', header, 8, 1, HEADER_BYTES, HEADER_BYTES + len(payload), len(records), flags,
                         len(session), len(paths[0]), len(paths[1]), client.stat().st_size, offset,
                         summary['factory_call'], summary['create_call'], summary['factory'], summary['device'],
                         summary['draws'], summary['presents'], summary['resets'], summary['final_release'],
                         summary['trace_thread'], summary['os_thread'])
        for at, value in ((128, inputs[str(trace)]), (160, inputs[str(client)]), (192, inputs[str(dll)]), (224, hashlib.sha256(payload).hexdigest())):
            header[at:at + 32] = bytes.fromhex(value)
        with (output / 'scene.nljoin').open('xb') as target:
            target.write(header); target.write(payload)
        report.update(pass_=True, summary=summary, records=len(records), plan_sha256=digest(output / 'scene.nljoin'),
                      trace_join_validated=True, capture_layer='above-northlight')
        report['pass'] = report.pop('pass_')
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        report['inputs_unchanged'] = all(Path(p).is_file() and digest(p) == value for p, value in inputs.items())
        (output / 'validation.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        if not report['inputs_unchanged']:
            raise ValueError('A frozen input changed while compiling the import plan')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('trace', 'snapshot-dir', 'client', 'stand-dll', 'tool-root', 'output'):
        parser.add_argument('--' + option, type=Path, required=True)
    parser.add_argument('--capture-wrapper', type=Path, help='Explicit private apitrace wrapper used by a real game capture')
    parser.add_argument('--qa-capture-report', type=Path, help='Verify relocated inputs against the closed QA package receipt')
    parser.add_argument('--present-frame', type=int, action='append', default=[],
                        help='Certify a zero-based Present ordinal and its World snapshot for image parity')
    parser.add_argument('--checkpoint-frame', type=int, action='append', default=[],
                        help='Certify a World checkpoint Present in its original Reset epoch')
    parser.add_argument('--allow-authored-transport', action='store_true',
                        help='Admit a truthfully labelled authored producer with a separate data-only client PE; never FPS acceptance')
    print(json.dumps(compile_plan(parser.parse_args()), indent=2))


if __name__ == '__main__':
    main()
