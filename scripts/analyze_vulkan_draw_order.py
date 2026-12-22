#!/usr/bin/env python3
"""Find opaque and transparent draw interleaving in stock Vulkan captures."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys


SUBMIT = re.compile(r'\bSUBMIT(?:2)? queue=\S+.*\bpresent=(\d+)')
PIPELINE = re.compile(
    r'\bPIPELINE ([\da-f]+) layout=\S+ rp=\S+ depth=(-?\d+)/(-?\d+)/op-?\d+ '
    r'stencil=-?\d+ blend0=(-?\d+)\([^)]* w([\da-f]+)\) attachments=\d+ flags=\S+ dyn=(\S+)')
BIND = re.compile(r'^    PIPELINE ([\da-f]+) point=0\b')
EFFECT_COPY = re.compile(r'^    PIPELINE ([\da-f]+) \(dyndepth of ([\da-f]+) ')
RENDER_PASS = re.compile(r'^    BEGIN_PASS rp=([\da-f]+) .* sp0\(color=[1-9]\d* depth=\d+ ')
SECONDARY = re.compile(r'^  secondary cb ([\da-f]+) \(')
EXECUTE = re.compile(r'^    EXECUTE (\d+):\s*(.*)')
DRAW = re.compile(r'^    DRAW(?:_\w+)?\b')
CLASS = re.compile(r'\bclass=([\w?]+)(?: (HIDDEN)\b)?')
GEOMETRY = {'terrain', 'wmo', 'model', 'detail'}
BLENDED = GEOMETRY | {'particle', 'particleunlit', 'projected', 'liquid', 'ripples', 'weather'}


# Core states 0 to 8, then cull mode, front face, topology and vertex stride. None of them changes depth writes or blending.
HARMLESS_DYNAMIC = {*'012345678', '1000267000', '1000267001', '1000267002', '1000267005'}


def classify(draw_class, state):
    if state is None:
        return 'untrusted'
    depth_test, depth_write, blend, write_mask, dynamic = state
    if not write_mask or not (dynamic == 'none' or set(dynamic.split(',')) <= HARMLESS_DYNAMIC):
        return 'untrusted'
    if draw_class in GEOMETRY and (depth_test, depth_write, blend) == (1, 1, 0):
        return 'opaque'
    if draw_class in BLENDED and depth_test in (0, 1) and depth_write == 0 and blend == 1:
        return 'transparent'
    return 'untrusted'


def summarize_pass(render_pass, secondaries, present):
    pass_handle, line, handles, primary_untrusted = render_pass
    positions = {'opaque': [], 'transparent': []}
    details = []
    for secondary_index, handle in enumerate(handles):
        block = secondaries.get(handle)
        if block is None:
            details.append({'index': secondary_index, 'handle': handle, 'missing': True})
            continue
        draws, nested = block
        counts = Counter(draw['kind'] for draw in draws)
        for draw_index, draw in enumerate(draws):
            if draw['kind'] in positions:
                positions[draw['kind']].append({'secondary_index': secondary_index, 'draw_index': draw_index, **draw})
        opaque = [i for i, draw in enumerate(draws) if draw['kind'] == 'opaque']
        transparent = [i for i, draw in enumerate(draws) if draw['kind'] == 'transparent']
        details.append({'index': secondary_index, 'handle': handle, 'counts': dict(counts),
                        'first_transparent_draw': transparent[0] if transparent else None,
                        'last_opaque_draw': opaque[-1] if opaque else None,
                        'has_nested_execution': nested})
    first = next(iter(positions['transparent']), None)
    last = positions['opaque'][-1] if positions['opaque'] else None
    untrusted = bool(primary_untrusted or any(item.get('missing') or item.get('has_nested_execution')
                       or item['counts'].get('untrusted') for item in details))
    after = None
    if first is None or last is None:
        order = 'insufficient_classified_draws'
    elif (first['secondary_index'], first['draw_index']) < (last['secondary_index'], last['draw_index']):
        order = 'interleaved'
    elif first['secondary_index'] == last['secondary_index']:
        order = 'ordered_within_secondary'
    elif untrusted:
        order = 'unproven_secondary_boundary'
    else:
        order = 'ordered_at_secondary_boundary'
        after = last['secondary_index']
    return {'present': present, 'line': line, 'render_pass': pass_handle, 'order': order,
            'last_opaque': last, 'first_transparent': first, 'untrusted': untrusted,
            'candidate_after_secondary': after, 'secondaries': details}


def analyze(lines):
    pipelines = {}
    secondaries = {}
    world_passes = []
    results = []
    present = None
    secondary = None
    active_pass = None
    graphics_pipeline = effect_copy = None
    for number, line in enumerate(lines, start=1):
        if match := PIPELINE.search(line):
            handle, depth_test, depth_write, blend, write_mask, dynamic = match.groups()
            state = (int(depth_test), int(depth_write), int(blend), int(write_mask, 16), dynamic)
            # A reused handle with different state cannot establish the state of earlier recorded draws.
            if handle in pipelines and pipelines[handle] != state:
                state = None
            pipelines[handle] = state
        elif match := SUBMIT.search(line):
            results.extend(summarize_pass(world_pass, secondaries, present) for world_pass in world_passes)
            present = int(match[1])
            world_passes.clear()
            secondaries.clear()
            secondary = active_pass = graphics_pipeline = None
        elif match := SECONDARY.match(line):
            secondary = match[1]
            secondaries[secondary] = ([], secondary in secondaries)
            active_pass = graphics_pipeline = None
        elif line.startswith('  cb '):
            secondary = active_pass = graphics_pipeline = None
        elif match := RENDER_PASS.match(line):
            active_pass = (match[1], number, [], [])
        elif line.startswith('    END_PASS'):
            if active_pass is not None and active_pass[2]:
                world_passes.append(active_pass)
            active_pass = None
        elif match := EXECUTE.match(line):
            if secondary is not None:
                secondaries[secondary] = (secondaries[secondary][0], True)
            elif active_pass is not None:
                handles = match[2].split()
                if len(handles) != int(match[1]):
                    raise ValueError(f'line {number} has an incomplete EXECUTE list')
                active_pass[2].extend(handles)
        elif match := BIND.match(line):
            graphics_pipeline, effect_copy = match[1], None
        elif match := EFFECT_COPY.match(line):
            effect_copy = match[1] if match[2] == graphics_pipeline else None
        elif DRAW.match(line):
            if active_pass is not None:
                active_pass[3].append(number)
            elif secondary is not None:
                match = CLASS.search(line)
                draw_class = match[1] if match else 'unknown'
                kind = 'hidden' if match and match[2] else classify(draw_class, pipelines.get(effect_copy or graphics_pipeline))
                secondaries[secondary][0].append({'line': number, 'kind': kind, 'class': draw_class,
                                                  'pipeline': graphics_pipeline})
            effect_copy = None
    results.extend(summarize_pass(world_pass, secondaries, present) for world_pass in world_passes)
    if not results:
        raise ValueError('no complete color and depth render pass executing secondaries')
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+', help='Vulkan layer logs with command-buffer captures')
    args = parser.parse_args()
    captures = {}
    for path in args.logs:
        try:
            with path.open(encoding='utf-8-sig', errors='replace') as log:
                captures[str(path.resolve())] = analyze(log)
        except (OSError, ValueError) as error:
            print(f'{path}: {error}', file=sys.stderr)
            return 1
    print(json.dumps({'index_base': 0, 'captures': captures}, indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
