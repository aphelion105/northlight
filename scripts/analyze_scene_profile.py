"""Join D3D9 Present windows, sampled shader costs and world-update events."""
import argparse
from bisect import bisect_left, bisect_right
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
from statistics import median

from northrend_frame_timing import summarize


DOMAINS = {1: 'terrain', 2: 'wmo', 3: 'grass', 4: 'models'}
FIELDS = re.compile(r'(\w+)=([^\s]+)')


def overlaps(start, end, phases, ends):
    """Intersect the drain with replay-thread submission on the same steady clock."""
    hit = []
    for i in range(bisect_right(ends, start), len(phases)):
        left, right, frame, name = phases[i]
        if left >= end:
            break
        duration = min(right, end) - max(left, start)
        if duration > 0:
            hit.append(dict(frame=frame, phase=name, ms=duration / 1e6))
    return hit


def field_values(fields):
    """Preserve hexadecimal shader identities, including leading zeroes."""
    result = {}
    for key, value in fields.items():
        if key not in ('vs', 'ps') and value.lstrip('-').isdigit():
            result[key] = int(value)
        elif re.fullmatch(r'-?[0-9]+[.][0-9]+', value):
            result[key] = float(value)
        else:
            result[key] = value
    return result


def atlas_channel_totals(rows):
    """Keep unknown readbacks distinct from measured zero changes."""
    totals = {}
    for row in rows:
        group = totals.setdefault('partial' if row['partial'] else 'complete', {})
        values = group.setdefault(row['channel'], dict(observations=0, comparable=0, written_bytes=0,
                                                        fine_changed_texel_bytes=None, coarse_changed_texel_bytes=None))
        values['observations'] += 1
        values['written_bytes'] += row['writtenBytes']
        if row['comparable']:
            values['comparable'] += 1
            for name, field in (('fine_changed_texel_bytes', 'fineChangedTexelBytes'),
                                ('coarse_changed_texel_bytes', 'coarseChangedTexelBytes')):
                values[name] = (values[name] or 0) + row[field]
    return totals


def player_windows(path, minimum_frame, background):
    selected, rejected = [], []
    with path.open(encoding='utf-8', errors='replace') as source:
        for line in source:
            if not line.startswith('FRAME interval '):
                continue
            row = dict(FIELDS.findall(line))
            if int(row['frame']) - int(row['samples']) < minimum_frame:
                reason = 'warmup'
            elif row.get('complete') == '0' or row['samples'] != '120':
                reason = row.get('reason', 'partial')
            elif row.get('focus') != str(int(not background)) or row['enabled'] != '1':
                reason = 'focus-or-effects'
            else:
                selected.append(row)
                continue
            rejected.append(dict(frame=int(row['frame']), samples=int(row['samples']), reason=reason))
    if not selected:
        raise ValueError('No complete Present windows for this focus mode and warm-up')
    return summarize(selected, background=background), rejected


def source_log(directory):
    path = Path(directory)
    if path.is_file():
        return path, None
    receipt = json.loads((path / 'validation.json').read_text(encoding='utf-8'))
    if receipt.get('status') != 'PASS':
        raise ValueError('A successful run receipt is required')
    path = path / 'northlight-renderer.log'
    if receipt.get('log_sha256'):
        digest = hashlib.sha256()
        with path.open('rb') as binary:
            for block in iter(lambda: binary.read(1 << 20), b''):
                digest.update(block)
        if digest.hexdigest() != receipt['log_sha256']:
            raise ValueError('Renderer log differs from the accepted receipt')
    return path, receipt


def mesh_updates(directory):
    """Keep cold and warm publications, incomplete builds and event loss by device epoch."""
    path, receipt = source_log(directory)
    builds, losses = {}, defaultdict(int)
    with path.open(encoding='utf-8', errors='replace') as source:
        for line in source:
            if not line.startswith(('MESH_UPDATE ', 'WORLD_UPDATE event=window ')):
                continue
            row = field_values(dict(FIELDS.findall(line)))
            identity = (row['device'], row['epoch'])
            if row['event'] == 'window':
                losses[identity] += row['droppedEvents']
                continue
            key = (*identity, row['buildId'])
            build = builds.setdefault(key, dict(device=key[0], epoch=key[1], build_id=key[2],
                                                events=[], stage_frames=[]))
            if row.get('rendererFrameKnown') == 0:
                row['rendererFrame'] = None
            build['stage_frames' if row['event'] == 'stage' else 'events'].append(row)
    for build in builds.values():
        stages = build['stage_frames']
        marks = {e['event']: e['monotonicNs'] for e in build['events']}
        for metric, first, last in (('worker_ms', 'worker-start', 'worker-ready'),
                                    ('publication_ms', 'begin', 'commit')):
            build[metric] = (marks[last] - marks[first]) / 1e6 if first in marks and last in marks else None
        build['stage_totals'] = {k: sum(s[k] for s in stages) for k in (
            'pagesCompleted', 'pagesReused', 'pageBytes', 'materialBytes', 'deviceCpuNs')} if stages else None
    return dict(log=str(path), scope='whole log', mesh_travel=receipt.get('mesh_travel') if receipt else None,
                builds=list(builds.values()), window_losses=[dict(device=d, epoch=e, dropped_events=count)
                for (d,e), count in losses.items()])


def analyze(directory, *, minimum_frame=0, background=False):
    path, receipt = source_log(directory)
    receipt_path = path.with_name('validation.json') if receipt is not None else None
    rejected = []
    if receipt is None:
        timing, rejected = player_windows(path, minimum_frame, background)
    else:
        timing = receipt.get('frame_timing') or {}
    windows = timing.get('windows', [])
    if not windows:
        raise ValueError('No measured Present windows')
    # finishFrameImpl gives the interval its ending renderer frame.
    warm, present_ms, intervals = set(), {}, []
    hz = timing.get('qpc_hz')
    previous = -1
    for window in windows:
        first, last = window['first_present'], window['last_present']
        if not previous < first <= last:
            raise ValueError('Ambiguous or out-of-order Present windows')
        previous = last
        warm.update(range(first, last + 1))
        ticks = window.get('qpc_deltas', [])
        if ticks and (not hz or len(ticks) != last-first+1 or min(ticks) <= 0):
            raise ValueError('Invalid Present window deltas or frequency')
        anchor = window.get('last_qpc')
        tick = anchor - sum(ticks) if anchor is not None else None
        for frame, delta in enumerate(ticks, first):
            present_ms[frame] = delta * 1000 / hz
            if tick is not None:
                intervals.append((tick*10**9//hz, (tick+delta)*10**9//hz, frame))
                tick += delta
    interval_ends = [item[1] for item in intervals]
    if any(b[0] < a[1] for a, b in zip(intervals, intervals[1:])):
        raise ValueError('Overlapping Present time anchors')

    def at_time(ns):
        index = bisect_left(interval_ends, ns)
        if index < len(intervals) and intervals[index][0] < ns:
            return intervals[index][2]
        return None

    native = defaultdict(lambda: defaultdict(float))
    materials = defaultdict(lambda: defaultdict(float))
    frame_ms, coverage, phases, effects, events = {}, {}, [], [], []
    capture, states, consumers = {}, {}, {}
    devices, shader_rows, updates, slow, material_bins = set(), [], [], {}, defaultdict(list)
    worlds, epochs, probe_requests, probe_serials = {}, [], {}, {}
    lifecycle, instrumentation, atlas_channels = [], {}, []
    shader_prefixes = ('SCENE_SHADER ', 'SCENE_SHADER_COVERAGE ', 'SCENE_SHADER_GPU ', 'SCENE_SHADER_GPU_COVERAGE ')
    with path.open(encoding='utf-8', errors='replace') as source:
        for line in source:
            if not line.startswith(('GPU frame ', 'SCENE_', 'EFFECT_SUBMISSION ', 'CSTREAM EVENT_QUEUE ', 'CPU capture split ',
                                    'MODEL capture state ', 'REPLAY_CONSUMERS ', 'FRAME slow frame=', 'WORLD_UPDATE ',
                                    'MESH_UPDATE ', 'GI_UPDATE ', 'GI_ATLAS_CHANNEL ', 'DEVICE lifetime event=create ', 'FRAME interval ', 'MATERIAL_PROFILE ')):
                continue
            fields = dict(FIELDS.findall(line))
            frame = int(fields.get('frame', fields.get('rendererFrame', -1)))
            if line.startswith(('DEVICE lifetime event=create ', 'FRAME interval ')):
                devices.add(int(fields.get('device', fields.get('id'))))
                if len(devices) > 1:
                    raise ValueError('Multiple devices share unlabelled GPU rows. Analyze a single-device session.')
            elif line.startswith(('WORLD_UPDATE ', 'MESH_UPDATE ', 'GI_UPDATE ')):
                row = field_values(fields)
                row['family'] = line.split('_', 1)[0]
                if row.get('device') != timing.get('device', row.get('device')):
                    continue
                if row['family'] == 'WORLD' and row['event'] == 'epoch':
                    epochs.append((frame, row['epoch']))
                eligible = frame in warm
                if row.get('rendererFrameKnown') == 0:
                    row['rendererFrame'] = None
                    row['observed_interval'] = at_time(row['monotonicNs'])
                    eligible = row['observed_interval'] is not None
                if row['family'] == 'GI':
                    key = (row['epoch'], row.get('requestId'))
                    serial_key = (*key, row.get('serial'))
                    if row['event'] == 'request':
                        probe_requests[key] = row['monotonicNs']
                    if row['event'] in ('partial', 'complete', 'activated', 'upload'):
                        probe_serials.setdefault(serial_key, {})[row['event']] = row['monotonicNs']
                    if eligible and row['event'] == 'first-use':
                        stages = probe_serials.get(serial_key, {})
                        ready = stages.get('partial' if row.get('partial') else 'complete')
                        used = row['monotonicNs']
                        def elapsed(start):
                            return (used - start) / 1e6 if start is not None and start <= used else None
                        lifecycle.append(dict(epoch=key[0], request_id=key[1], serial=row['serial'], frame=frame,
                                              partial=row.get('partial'), from_request_ms=elapsed(probe_requests.get(key)),
                                              from_worker_ready_ms=elapsed(ready), from_activation_ms=elapsed(stages.get('activated')),
                                              from_upload_ms=elapsed(stages.get('upload'))))
                if row['event'] == 'window':
                    eligible = any(f in warm for f in range(row['firstFrame'], frame + 1))
                if row['family'] == 'WORLD' and row['event'] in ('frame', 'unavailable'):
                    worlds[row['epoch'], frame] = row
                if eligible:
                    updates.append(row)
            elif line.startswith('GI_ATLAS_CHANNEL ') and frame in warm:
                row = field_values(fields)
                if row['device'] == timing.get('device', row['device']):
                    if not row['comparable']:
                        row['fineChangedTexelBytes'] = row['coarseChangedTexelBytes'] = None
                    atlas_channels.append(row)
            elif line.startswith(shader_prefixes) and frame in warm:
                shader_rows.append(dict(record=line.split()[0], **field_values(fields)))
            elif line.startswith('MATERIAL_PROFILE ') and frame in warm:
                instrumentation[frame] = field_values(fields)
            elif line.startswith('FRAME slow frame=') and frame in warm:
                slow[frame] = field_values(fields)
            elif line.startswith('SCENE_SUBMISSION '):
                bounds = [int(fields[key]) for key in ('startNs', 'sceneEndNs', 'effectsEndNs', 'endNs')]
                if 0 < bounds[0] <= bounds[1] <= bounds[2] <= bounds[3]:
                    phases.extend((left, right, frame, name) for left, right, name in
                                  zip(bounds, bounds[1:], ('GameScene', 'effects submission', 'late submission')))
            elif line.startswith('EFFECT_SUBMISSION '):
                effects.append((int(fields['startNs']), int(fields['endNs']), frame, fields['pass']))
            elif line.startswith('CSTREAM EVENT_QUEUE '):
                if 'longestDrainStartNs' in fields:
                    events.append(fields)
            elif frame in warm:
                if (line.startswith('GPU frame ') and line.count(' GameScene=') == 1
                        and fields.get('marks_truncated') != '1'):
                    frame_ms[frame] = float(fields['GameScene'].removesuffix('ms'))
                elif line.startswith('SCENE_GPU_COVERAGE '):
                    coverage[frame] = fields
                elif line.startswith('SCENE_GPU '):
                    stage, ms = fields['stage'], float(fields['ms'])
                    material_bins[frame].append(field_values(fields))
                    if stage == 'nativeDraw':
                        native[frame][DOMAINS.get(int(fields['domain']), 'other native')] += ms
                    else:
                        materials[frame][stage] += ms
                elif line.startswith('CPU capture split '):
                    capture[frame] = float(fields['captureWorld'].removesuffix('ms'))
                elif line.startswith('MODEL capture state '):
                    states[frame] = {k: int(fields[k]) for k in ('pixelBorrows', 'pixelGets', 'samplerPairs')}
                elif line.startswith('REPLAY_CONSUMERS '):
                    consumers.setdefault(frame, {})[fields['class']] = {
                        k: int(fields[k]) for k in ('neither', 'shadowOnly', 'giOnly', 'both')}
    phases.sort()
    effects.sort()
    effect_ends = [row[1] for row in effects]
    ends = [row[1] for row in phases]
    if any(b[0] < a[1] for sequence in (phases, effects) for a, b in zip(sequence, sequence[1:])):
        raise ValueError('Overlapping timelines require device-specific analysis')
    scene_rows = []
    for frame, data in sorted(coverage.items()):
        if frame not in frame_ms or data['complete'] != '1' or data['measured'] != data['attempted']:
            continue
        total = float(data['sumIntervalsMs'])
        scene_rows.append(dict(frame=frame, game_scene_ms=frame_ms[frame], tagged_ms=total,
                               residual_ms=frame_ms[frame] - total, measured=int(data['measured']),
                               native_ms=dict(native[frame]), material_ms=dict(materials[frame]), bins=material_bins[frame]))
    drains = []
    for fields in events:
        start, end = (int(fields[k]) for k in ('longestDrainStartNs', 'longestDrainEndNs'))
        hits = overlaps(start, end, phases, ends)
        if not any(row['frame'] in warm for row in hits):
            continue
        ms = (end - start) / 1e6
        drains.append(dict(game_frame=int(fields['gameFrame']), longest_ms=ms,
                           effect_pass_overlaps=overlaps(start, end, effects, effect_ends),
                           uncovered_ms=round(ms - sum(row['ms'] for row in hits), 6), overlaps=hits,
                           samples=int(fields['samples']), queued_in_sample=int(fields['queuedCommands']),
                           retired_in_sample=int(fields['retiredCommands'])))
    epochs.sort()
    slow_frames = []
    worst = sorted(present_ms, key=present_ms.get, reverse=True)[:5]
    for frame in sorted(set(worst).union(slow)):
        epoch = next((epoch for start, epoch in reversed(epochs) if start <= frame), None)
        history = [worlds.get((epoch, n)) for n in range(max(frame-2, 0), frame+1)]
        slow_frames.append(dict(renderer_frame=frame, present_ms=present_ms.get(frame), game_scene_ms=frame_ms.get(frame),
                                retained_phases=slow.get(frame), update_history=history))
    return dict(validation=str(receipt_path) if receipt_path else None, log=str(path), warm_frames=len(warm),
                present_summary={k:v for k,v in timing.items() if k != 'windows'},
                selected_windows=[(w['first_present'], w['last_present']) for w in windows], rejected_windows=rejected,
                slow_frames=slow_frames, shader_rows=shader_rows, updates=updates,
                gi_first_uses=lifecycle, gi_atlas_channels=atlas_channels, gi_atlas_channel_totals=atlas_channel_totals(atlas_channels),
                material_instrumentation=instrumentation,
                coverage_samples=len(coverage), scene_rows=scene_rows, capture_world_ms=capture,
                capture_world_median_ms=median(capture.values()) if capture else None,
                state_reads=states, replay_consumers=consumers,
                event_drains=sorted(drains, key=lambda row: -row['longest_ms']))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    parser.add_argument('--minimum-frame', type=int, default=0, help='Warm-up before complete player-log windows')
    parser.add_argument('--background', action='store_true', help='Select background windows in a player log')
    parser.add_argument('--mesh-updates', action='store_true', help='Follow whole-log mesh builds, including smoke runs without timing windows')
    args = parser.parse_args()
    if args.mesh_updates and (args.minimum_frame or args.background):
        parser.error('--mesh-updates uses the whole log and does not select Present windows')
    result = mesh_updates(args.run) if args.mesh_updates else analyze(args.run, minimum_frame=args.minimum_frame, background=args.background)
    print(json.dumps(result, indent=2))
