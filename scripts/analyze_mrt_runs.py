"""Summarize physical instancing opportunities in sampled DX9 material draws."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path


GAPS = {4: 'texture', 8: 'shader', 16: 'geometry binding', 32: 'pixel constants',
        64: 'raster or sampler', 128: 'render target', 256: 'other command', 512: 'publication or express'}


def indexed_neighbors(rows):
    """Measure replay continuity, including draws without a fused material."""
    totals = Counter()
    for prev, draw in zip(rows, rows[1:]):
        gaps = int(draw[3], 16)
        # A publication boundary can end a lookahead even if state did not
        # change. Anything except vertex constants breaks this window.
        if gaps & ~3 or prev[6] != '4' or draw[6] != '4' or prev[4:6] != draw[4:6]:
            continue
        if not int(draw[4], 16) or not int(draw[5], 16):
            continue
        totals['adjacent'] += 1
        totals['second_draw_ns'] += int(draw[14])
        totals['fixed_registers' if gaps & 2 else 'pose_only' if gaps else 'no_commands'] += 1
        if draw[7:12] == prev[7:12]:
            totals['same_range'] += 1
        if draw[12] == '1' or prev[12] == '1':
            totals['touches_material_mrt'] += 1
    return totals


def summarize(rows):
    pairs = {}
    previous = None
    run_length = 1
    for row in rows:
        _, _, _, gap, vs, ps, *tail = row
        topology, base, minimum, vertices, start, primitives, fused, same_material, ns = map(int, tail)
        geometry = (base, minimum, vertices, start, primitives)
        pair = vs + ':' + ps
        if not fused:
            previous = None
            run_length = 1
            continue
        totals = pairs.setdefault(pair, Counter())
        totals['fused'] += 1
        totals['fused_ns'] += ns
        if previous is None or previous[0] != pair:
            totals['after different draw or pair'] += 1
            run_length = 1
        else:
            gaps = int(gap, 16)
            barriers = [label for bit, label in GAPS.items() if gaps & bit]
            if not same_material:
                barriers.append('material bindings or constants')
            if (not gaps and same_material and topology == previous[1] == 4 and base == previous[2][0]
                    and geometry != previous[2]):
                totals['same-state different-range neighbors'] += 1
                if previous[2][3] + 3 * previous[2][4] == start:
                    totals['contiguous index neighbors'] += 1
            if topology != 4 or previous[1] != topology or geometry != previous[2]:
                barriers.append('topology or index range')
            for reason in barriers:
                totals[reason] += 1
            if barriers or run_length == 32:
                run_length = 1
            else:
                if run_length == 1:
                    totals['runs'] += 1
                    totals['candidate_group_ns'] += previous[3]
                run_length += 1
                totals['potential_saved'] += 1
                totals['candidate_group_ns'] += ns
                totals['peak'] = max(totals['peak'], run_length)
                if gaps & 2:
                    totals['requires fixed-register proof'] += 1
        previous = pair, topology, geometry, ns
    return {'indexed': len(rows), 'pairs': pairs, 'neighbors': indexed_neighbors(rows)}


def analyze(capture, first, last):
    frames = {}
    pending = []
    with capture.open(newline='') as stream:
        for row in csv.reader(stream):
            if len(row) < 3 or not row[1].isdigit():
                raise ValueError('Invalid MRT census row')
            frame = int(row[1])
            if not first <= frame <= last:
                continue
            if row[0] == 'D' and len(row) == 15:
                if int(row[2]) != len(pending) + 1 or (pending and pending[0][1] != row[1]):
                    raise ValueError(f'Incomplete draw order at frame {frame}')
                pending.append(row)
            elif row[0] == 'E' and len(row) == 3 and frame not in frames:
                if int(row[2]) != len(pending) or (pending and pending[0][1] != row[1]):
                    raise ValueError(f'Incorrect frame trailer at {frame}')
                frames[frame] = summarize(pending)
                pending = []
            else:
                raise ValueError(f'Invalid census record at frame {frame}')
    if pending or not frames:
        raise ValueError('No complete sample or unterminated sample in the selected window')
    return frames


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path, help='Scene directory containing result.json and mrt-runs.csv')
    args = parser.parse_args()
    result = json.loads((args.run / 'result.json').read_bytes())
    if result['status'] != 'PASS' or result['runtime']['quality_settings'].get('AutoBump') != 1:
        parser.error('A validated run with material detail enabled is required')
    timing = result['present_timing']
    frames = analyze(args.run / 'mrt-runs.csv', timing['first_present'] + 1, timing['last_present'] - 1)
    print(json.dumps(frames, indent=2))


if __name__ == '__main__':
    main()
