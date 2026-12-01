"""Join deep D3D9 scene timestamps and EVENT drain intervals from a private run."""
import argparse
from bisect import bisect_right
from collections import defaultdict
import json
from pathlib import Path
import re
from statistics import median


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


def analyze(directory):
    receipt = json.loads((directory / 'validation.json').read_text(encoding='utf-8'))
    windows = receipt['frame_timing']['windows']
    if receipt['status'] != 'PASS' or not windows:
        raise ValueError('A successful run with measured Present windows is required')
    warm = {present - 1 for window in windows
            for present in range(window['first_present'], window['last_present'] + 1)}
    native = defaultdict(lambda: defaultdict(float))
    materials = defaultdict(lambda: defaultdict(float))
    frame_ms, coverage, phases, effects, events = {}, {}, [], [], []
    capture, states, consumers = {}, {}, {}
    with (directory / 'northlight-renderer.log').open(encoding='utf-8', errors='replace') as source:
        for line in source:
            if not line.startswith(('GPU frame ', 'SCENE_', 'EFFECT_SUBMISSION ', 'CSTREAM EVENT_QUEUE ', 'CPU capture split ',
                                    'MODEL capture state ', 'REPLAY_CONSUMERS ')):
                continue
            fields = dict(FIELDS.findall(line))
            frame = int(fields.get('frame', fields.get('rendererFrame', -1)))
            if line.startswith('SCENE_SUBMISSION '):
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
        if frame not in frame_ms or data['complete'] != '1':
            continue
        total = float(data['sumIntervalsMs'])
        scene_rows.append(dict(frame=frame, game_scene_ms=frame_ms[frame], tagged_ms=total,
                               residual_ms=frame_ms[frame] - total, measured=int(data['measured']),
                               native_ms=dict(native[frame]), material_ms=dict(materials[frame])))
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
    return dict(validation=str(directory / 'validation.json'), warm_frames=len(warm),
                coverage_samples=len(coverage), scene_rows=scene_rows, capture_world_ms=capture,
                capture_world_median_ms=median(capture.values()) if capture else None,
                state_reads=states, replay_consumers=consumers,
                event_drains=sorted(drains, key=lambda row: -row['longest_ms']))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    print(json.dumps(analyze(parser.parse_args().run), indent=2))
