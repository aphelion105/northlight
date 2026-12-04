"""Summarize a RenderProfile=1 renderer log for performance A/B comparisons (no game needed).

Sample-frame stages are joined by frame number and grouped by game draw count
(DRAWGATE draws=), which removes most of the scene mismatch between two routes.
CSTREAM, latency and slow-frame lines are per window or per event, so they are
reported for the whole session. Stage medians are independent and must not be summed.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

BUCKETS = ((500, 1500), (1500, 2500), (2500, 3500), (3500, 4500), (4500, 6000))
FIELD = re.compile(r'([\w/]+)~?=(-?\d+(?:\.\d+)?)')  # "recordMs~=" marks a sampled estimate


def fields(line):
    return {k: float(v) for k, v in FIELD.findall(line)}


def stats(values):
    values = sorted(values)
    if not values:
        return None
    n = len(values)
    return dict(n=n, p50=values[n // 2] if n % 2 else (values[n // 2 - 1] + values[n // 2]) / 2,
                p90=values[min(n - 1, round(0.9 * (n - 1)))], max=values[-1])


def summarize(text):
    frames, intervals, windows, latency, slow, slow_10, image_locks = {}, [], [], [], {}, {}, []
    census = passes = {}
    for line in text.splitlines():
        if line.startswith(('DRAWGATE frame=', 'CPU profile frame=', 'CPU cleanup split frame=', 'GPU frame frame=')):
            kind, rest = line.split(' frame=', 1)
            row = fields('frame=' + rest)
            frames.setdefault(int(row['frame']), {})[kind] = row
        elif line.startswith('FRAME interval '):
            row = fields(line)
            if row.get('samples') == 120 and row.get('focus') == 1 and row.get('enabled') == 1:
                intervals.append(row)
        elif line.startswith('CSTREAM cmds='):
            game = fields(line.split('game[per frame]:', 1)[1]) if 'game[per frame]:' in line else {}
            whole = fields(line.split(' game[per frame]:')[0])
            windows.append(dict(gameBusyMs=game.get('ms'), syncMs=game.get('syncMs'), syncCalls=game.get('sync'),
                                presentWaitMs=game.get('presentWaitMs'), lockMs=game.get('lockMs'),
                                recordMs=game.get('recordMs'), replayBusyMs=whole.get('replayBusyMs/frame'),
                                frames=whole.get('frames')))
            census = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', (re.search(r'census\[([^]]*)\]', line) or [''])[0])}
            passes = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', (re.search(r' pass\[([^]]*)\]', line) or [''])[0])}
        elif line.startswith('CSTREAM GPU latency '):
            latency.append(fields(line)['waitMs'])
        elif line.startswith('FRAME slow frame='):
            row = fields(line)
            terms = {k: row.get(k + 'Ms', 0.0) for k in ('scene', 'effects', 'tail', 'finish', 'present')}
            dominant = max(terms, key=terms.get)
            slow[dominant] = slow.get(dominant, 0) + 1
            for term, ms in terms.items():
                slow_10[term] = slow_10.get(term, 0) + (ms >= 10)
        elif line.startswith('CSTREAM IMAGE_LOCK_LONG '):
            image_locks.append(fields(line))

    buckets = {}
    for low, high in BUCKETS:
        rows = [f for f in frames.values() if 'DRAWGATE' in f and 'CPU profile' in f and low <= f['DRAWGATE']['draws'] < high]
        cpu = {k: stats([r['CPU profile'][k] for r in rows if k in r['CPU profile']])
               for k in ('total', 'capture', 'drawGate', 'drawHooks', 'effects', 'cleanup')}
        cpu['drawHooksUsPerDraw'] = stats([r['CPU profile']['drawHooks'] * 1000 / r['DRAWGATE']['draws'] for r in rows if 'drawHooks' in r['CPU profile']])
        split = {k: stats([r['CPU cleanup split'][k] for r in rows if k in r.get('CPU cleanup split', {})])
                 for k in ('worldMs', 'waterMs', 'surfaceMs', 'materialsMs', 'normalsMs', 'remainderMs')}
        buckets[f'{low}-{high}'] = dict(frames=len(rows), draws=stats([r['DRAWGATE']['draws'] for r in rows]),
                                        cpu_profile_ms=cpu, cpu_cleanup_split_ms=split,
                                        gpu_frame_total_ms=stats([r['GPU frame']['total'] for r in rows if 'GPU frame' in r]))
    stream_frames = windows[-1]['frames'] if windows and windows[-1]['frames'] else None
    modes = {}
    for row in image_locks:
        modes[str(int(row.get('mode', -1)))] = modes.get(str(int(row.get('mode', -1))), 0) + 1
    return {
        'scope': 'Per-frame stages are RenderProfile sample frames (1 in 127) bucketed by DRAWGATE draws; '
                 'stream, latency and slow-frame figures cover the whole session. Medians are independent: do not sum them.',
        'frame_interval_mean_ms': stats([r['meanMs'] for r in intervals]),
        'frame_interval_p50_ms': stats([r['p50Ms'] for r in intervals if 'p50Ms' in r]),  # spike-robust headline
        'draw_buckets': buckets,
        'cstream_windows': {k: stats([w[k] for w in windows if w[k] is not None])
                            for k in ('gameBusyMs', 'syncMs', 'syncCalls', 'presentWaitMs', 'lockMs', 'recordMs', 'replayBusyMs')},
        'sync_census': dict(total=census, pass_reasons=passes, stream_frames=stream_frames,
                            per_frame={k: v / stream_frames for k, v in census.items()} if stream_frames else {}),
        'gpu_latency': dict(windows=len(latency), total_wait_ms=round(sum(latency), 3),
                            windows_over_50ms=sum(w > 50 for w in latency)),
        'slow_frames_by_dominant_term': slow,
        'slow_frames_with_term_over_10ms': slow_10,  # presentMs>=10 marks a GPU hitch (CPP-REVIEW 2e)
        'image_lock_long': dict(count=len(image_locks), by_mode=modes,
                                max_lock_api_ms=max((r.get('lockApiNs', 0) / 1e6 for r in image_locks), default=0)),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('log', type=Path)
    parser.add_argument('--output', type=Path, help='JSON report path (default: stdout)')
    args = parser.parse_args()
    raw = args.log.read_bytes()
    report = summarize(raw.decode('utf-8', errors='replace'))
    report['log'] = args.log.name
    report['log_sha256'] = hashlib.sha256(raw).hexdigest()
    text = json.dumps(report, indent=2) + '\n'
    if args.output:
        args.output.write_text(text, encoding='utf-8')
        print(args.output)
    else:
        print(text, end='')


if __name__ == '__main__':
    main()
