"""Measure the same live Dalaran, Ratchet and Valgarde workloads on Windows backends."""

import argparse
from collections import Counter
from contextlib import ExitStack
from datetime import datetime, timezone
import csv
import ctypes
from ctypes import wintypes
import json
import math
import os
from pathlib import Path
import re
import shutil
from statistics import mean, median
import struct
import subprocess
import sys
import time
import uuid

import run_northrend_baseline as live
import northrend_fixture_server as fixture
import gameplay_runtime
import vk_validation
import stress_route
import client_archives
import tideglass_receipt
from package_vulkan_layer import PACKAGE_FILES as VKLAYER_FILES

SCENES = {
    'crowd8': ('crowd', fixture.SMALL_BENCHMARK_CROWD),
    'crowd128': ('crowd', fixture.DEFAULT_CROWD_SIZE),
    'crowd512': ('m2-stress', fixture.M2_STRESS_SIZE),
    'ratchet': (fixture.RATCHET_PAN, fixture.RATCHET_CROWD_SIZE),
    'valgarde': (fixture.VALGARDE, fixture.VALGARDE_CROWD_SIZE),
    'underwater': (fixture.SUBMERGED, fixture.SMALL_BENCHMARK_CROWD),
    'sewers': (fixture.SEWERS, fixture.SMALL_BENCHMARK_CROWD),
    'harbour': (fixture.HARBOUR, fixture.SMALL_BENCHMARK_CROWD),
    'magma': (fixture.MAGMA, fixture.SMALL_BENCHMARK_CROWD),
    'undercity': (fixture.UNDERCITY, fixture.SMALL_BENCHMARK_CROWD),
    'aurora': (fixture.AURORA, fixture.SMALL_BENCHMARK_CROWD),
    'canopy': (fixture.CANOPY, fixture.SMALL_BENCHMARK_CROWD),
    'felwood': (fixture.FELWOOD, fixture.SMALL_BENCHMARK_CROWD),
    'quest': (fixture.QUEST, len(fixture.QUEST_STATUS)),
    'stormwind': (fixture.STORMWIND, fixture.SMALL_BENCHMARK_CROWD),
    'throne': (fixture.THRONE, fixture.SMALL_BENCHMARK_CROWD),
    'goldshire_inn': (fixture.GOLDSHIRE_INN, fixture.SMALL_BENCHMARK_CROWD),
    'grizzly': (fixture.GRIZZLY_TRANSMISSION, fixture.SMALL_BENCHMARK_CROWD),
    stress_route.SCENE: (fixture.RATCHET_PAN, stress_route.COUNT),
}
ROTATING_SCENES = frozenset({'ratchet', 'valgarde'})
FLYING_WORLDS = frozenset((fixture.HARBOUR, fixture.MAGMA, fixture.AURORA, fixture.SEWERS, fixture.CANOPY, fixture.FELWOOD,
                           fixture.UNDERCITY, fixture.GRIZZLY_TRANSMISSION))
CASES = {
    'stock-x86': ('Wow.exe', '', 'GxWindowClassD3d'),
    'stock-x64': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'stock-d3d11': ('WowClient64.exe', '-d3d11', 'GxWindowClassD3d11'),
    'x64-d3d11': ('WowClient64.exe', '-d3d11', 'GxWindowClassD3d11'),
    'stock-vulkan': ('WowClient64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'x64-vklayer': ('WowClient64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'x86-dxvk': ('Wow.exe', '', 'GxWindowClassD3d'),
    'x86-native': ('Wow.exe', '', 'GxWindowClassD3d'),
    'x86-native-hdr': ('Wow.exe', '', 'GxWindowClassD3d'),
    'x64-native': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'x64-dxvk': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'native-d3d9ex': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-d3d9ex-hdr': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-vulkan': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'native-vulkan-hdr': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
}
NATIVE_PROXY_CASES = frozenset({'x86-native', 'x86-native-hdr', 'x64-native'})
PROXY_CASES = NATIVE_PROXY_CASES | {'x86-dxvk', 'x64-dxvk'}
VALIDATION_LOG = 'vulkan-validation.log'
LAYER_TIMING_PERIOD = 30   # world passes between the layer's per-pass GPU timing lines; several fall inside the timed window
NORTHLIGHT_D3D9_CASES = PROXY_CASES | {'native-d3d9ex', 'native-d3d9ex-hdr'}
PRESENT_TRACE_CASES = frozenset({'x64-d3d11', 'x64-vklayer', 'native-vulkan', 'native-vulkan-hdr'})
PRESENT_CASES = NORTHLIGHT_D3D9_CASES | PRESENT_TRACE_CASES
GAME_SCREENSHOT_CASES = frozenset({'x86-dxvk', 'x86-native', 'x64-dxvk', 'stock-vulkan', 'x64-vklayer', 'native-vulkan'})
WALK_KEYS = {'forward': 0x57, 'turn-left': 0x41, 'turn-right': 0x44}   # W, A and D, bound in WALK_BINDINGS
WALK_BINDINGS = b'BINDINGMODE 0\r\nbind W MOVEFORWARD\r\nbind A TURNLEFT\r\nbind D TURNRIGHT\r\n'
WALK_MOVING_FLAGS = 0x100F   # forward, backward, strafe left, strafe right and falling
WALK_SETTLE_NS = 1_000_000_000
WALK_MOVE_GAP_NS = 1_500_000_000   # a moving client reports every half second
ADDON = 'NorthlightGameplayBenchmark'
EXPLORE_OPTIONS = frozenset((
    'explore', 'case', 'scene', 'spawn', 'spawn_map', 'client', 'data', 'point_transmission_cache', 'locale', 'runtime', 'backend', 'dxvk_hdr', 'dxvk2',
    'dxvk_adapter', 'vulkan_shaders', 'graphics', 'output', 'resolution', 'msaa', 'desktop', 'timeout', 'keep_client',
    'rain', 'snow', 'sand', 'weather', 'world_minute', 'effects', 'horizon_haze', 'stock_spell_fog', 'evidence_family',
    'shared_settings', 'reflection_distance', 'engine_mode', 'cpu_simd', 'cache_placement', 'gi_ray_query', 'walk_route'))
FIXTURES = Path(__file__).with_name('fixtures') / 'gameplay-benchmark'
RUNTIME_FILES = ('northlight-assets.bin', 'northlight-quality.ini', 'celestial-profiles.ini',
                 'shadow-range-profiles.ini', 'water-core.dll', 'water.ini', 'water-host.ini')
PRESENT_TRACE = 'northlight-present.log'
LOGS = (live.LOG, PRESENT_TRACE, 'water-core.log', 'Logs/gx.log', 'Logs/d3d11.log', 'ReShade.log', 'Logs/vulkan.log', 'Logs/wow_client.log', 'Logs/GlueXML.log', 'Logs/Extensions.log',
        'Logs/DevLua.log', 'northlight/northlight.vulkan.log', 'Wow_d3d9.log', 'WowClient64_d3d9.log')


def stats(frames, elapsed_ms):
    slowest = sorted(frames, reverse=True)[:math.ceil(len(frames) / 1000)]
    return {'avg_fps': len(frames) * 1000 / elapsed_ms, 'low_0_1_fps': 1000 / mean(slowest),
            'low_sample_count': len(slowest), 'frames': len(frames), 'window_seconds': elapsed_ms / 1000,
            'worst_ms': slowest[0]}


def read_timing(events, scene, seconds=10, *, westfall=None):
    duration_ms = seconds * 1000
    fixture_scene, count = SCENES[scene]
    quest_givers = fixture.QUEST_STATUS if fixture_scene == fixture.QUEST else ()
    if westfall:
        if scene != 'crowd512' or count != westfall.count:
            raise ValueError('Unexpected scene for Westfall NPCs')
        spawn = westfall.stamp
    else:
        roster = fixture.scene_roster(fixture_scene, count)
        spawn = fixture.spawn_record(roster, b''.join(fixture.crowd_packets(roster, quest_givers)))
    arm = f'BENCH_ARM actors={count}'
    if events.count(spawn) != 1 or events.count(arm) != 1 or events.index(spawn) >= events.index(arm):
        raise ValueError('The loopback server did not arm the expected equipped roster')
    if westfall:
        names = [e for e in events[events.index(spawn) + 1:events.index(arm)] if e.startswith('NPC_TEMPLATE ')]
        if sorted(names) != sorted(f'NPC_TEMPLATE entry={entry}' for entry in westfall.templates):
            raise ValueError('Incomplete or unexpected Westfall creature queries')
    if quest_givers and any(f'QUEST_GIVER_STATUS guid={guid} status={status}' not in events[:events.index(arm)]
                            for guid, status in quest_givers.items()):
        raise ValueError('The loopback server did not give each quest NPC its expected status')
    evidence = [line for line in events[events.index(arm) + 1:] if line.startswith(('BENCH phase=', 'BENCH_PAYLOAD '))]
    rotating = scene in ROTATING_SCENES
    phases = ('start', 'right', 'done') if rotating else ('start', 'done')
    ticks = {}
    for phase, line in zip(phases, evidence):
        marker = re.fullmatch(rf'BENCH phase={phase} tick_ns=(\d+)', line)
        if not marker:
            raise ValueError(f'Missing or reordered phase: {phase}')
        ticks[phase] = int(marker[1])
    if len(ticks) != len(phases) or sorted(set(ticks.values())) != list(ticks.values()):
        raise ValueError('Invalid timing markers for the requested window')
    payload = evidence[len(phases):]
    header = re.fullmatch(r'BENCH_PAYLOAD header:(\d+):(\d+):(\d+\.\d+)', payload[0]) if payload else None
    if not header or payload[-1] != 'BENCH_PAYLOAD complete':
        raise ValueError('Incomplete game-frame stream')
    expected, turn = map(int, header.groups()[:2])
    elapsed = float(header[3])
    frames = []
    for line in payload[1:-1]:
        batch = re.fullmatch(r'BENCH_PAYLOAD data:(\d+):(\d+\.\d+(?:,\d+\.\d+)*)', line)
        if not batch or int(batch[1]) != len(frames) + 1:
            raise ValueError('Missing, invalid or reordered game-frame batch')
        frames.extend(float(value) for value in batch[2].split(','))
    if (not frames or len(frames) != expected or min(frames) <= 0 or elapsed < duration_ms - 1 or
            elapsed - frames[-1] > duration_ms + .001 or abs(elapsed - sum(frames)) > 5):
        raise ValueError('Frame count or elapsed time differs from the timing payload')
    if abs((ticks['done'] - ticks['start']) / 1e6 - elapsed) > 600:
        raise ValueError('Invalid timing markers for the requested window')
    report = {'roster_sha256': spawn.rsplit('=', 1)[1],
              'phase_tick_ns': ticks, 'timing': stats(frames, elapsed)}
    if westfall:
        report.update(scene_variant='westfall-npcs', npc_templates_queried=len(westfall.templates),
                      actors_spawned=westfall.count, fixture_sha256=westfall.digest, observer=westfall.observer)
    else:
        report['actors_queried'] = count
    if rotating:
        midpoint = sum(frames[:turn])
        if (not 0 < turn < len(frames) or midpoint < 4999 or midpoint - frames[turn - 1] > 5000.001 or
                abs((ticks['right'] - ticks['start']) / 1e6 - midpoint) > 600):
            raise ValueError('The camera rotation did not reverse around the midpoint')
        report['sweeps'] = {name: stats(part, sum(part)) for name, part in
                            (('left', frames[:turn]), ('right', frames[turn:]))}
    elif turn:
        raise ValueError('A stationary scene reported a rotation')
    return report, frames


def crowd_frame_luma(source):
    """Sample one pixel per 8x8 tile in each stationary Dalaran frame."""
    pitch = 1920 * 4
    for _ in range(310):
        frame = source.read(pitch * 1080)
        if len(frame) != pitch * 1080:
            raise ValueError('Truncated crowd video')
        grid = b''.join(frame[y * pitch:(y + 1) * pitch] for y in range(4, 1080, 8))
        yield bytes((77 * r + 150 * g + 29 * b) >> 8
                    for b, g, r in zip(grid[16::32], grid[17::32], grid[18::32]))


def crowd_video_transients(luma, first):
    """Flag large one-frame flashes while allowing ordinary character movement."""
    before = current = None
    peak, flagged = 0, []
    for index, after in enumerate(luma):
        if before is not None:
            count = sum(abs(a - c) < 12 and abs(a - b) >= 40 and abs(b - c) >= 40
                        for a, b, c in zip(before, current, after))
            peak = max(peak, count)
            if count * 20 >= len(current):
                flagged.append(first + index - 1)
        before, current = current, after
    if flagged:
        raise ValueError(f'Large single-frame crowd changes at renderer frames {flagged}')
    return peak


def crowd_video_report(lines, output):
    """Match the raw capture to exact renderer frame numbers, including warmup."""
    rows = [line for line in lines if line.startswith('CROWD_VIDEO ')]
    if len(rows) != 1 or not rows[0].startswith('CROWD_VIDEO first='):
        raise ValueError('Missing or incomplete crowd video')
    data = dict(part.split('=', 1) for part in rows[0].split()[1:])
    first, last = int(data['first']), int(data['last'])
    video = output / 'crowd-1920x1080.bgra'
    if (last - first + 1 != 310 or data['count'] != '310' or data['width'] != '1920' or
            data['height'] != '1080' or not video.is_file() or video.stat().st_size != 310 * 1920 * 1080 * 4):
        raise ValueError('Invalid crowd frame sequence or video size')
    with video.open('rb') as source:
        peak = crowd_video_transients(crowd_frame_luma(source), first)
    return {'file': video.name, 'format': 'bgra', 'width': 1920, 'height': 1080, 'frames': 310,
            'peak_transient_samples': peak, 'samples_per_frame': 240 * 135,
            'first_frame': first, 'last_frame': last, 'fps_eligible': False}


def crowd_workload_samples(lines, timing):
    """Attach the last logged budgets to each in-window material sample."""
    radius = normal_mib = None
    samples = []
    for line in lines:
        if not line.startswith(('SHADOW experiment ', 'CPUBUDGET level ', 'AUTONORMAL_BUDGET ',
                                'MATERIAL_M2_FUSION ')):
            continue
        row = dict(part.split('=', 1) for part in line.split() if '=' in part)

        def number(key):
            value = row.get(key, '')
            return int(value) if value.isascii() and value.isdecimal() and len(value) <= 10 else None

        if line.startswith('SHADOW experiment '):
            radius = number('actorShadowRadius')
        elif line.startswith('CPUBUDGET level '):
            # Changes have no Present ID. Only report the preceding log value.
            radius = number('radius')
        elif line.startswith('AUTONORMAL_BUDGET '):
            normal_mib = number('newMiB')
        else:
            frame, fused, candidates = number('frame'), number('fused'), number('candidates')
            if (frame is not None and timing['first_present'] <= frame <= timing['last_present']
                    and fused is not None and candidates is not None and fused <= candidates):
                samples.append(dict(frame=frame, fused=fused, candidates=candidates,
                                    last_shadow_radius_yards=radius, last_normal_budget_mib=normal_mib))
    return samples


def crowd_entry_report(lines, timing, mode):
    """Report entry proposals separately from excluded native submissions."""
    totals, tested, seen = Counter(), {}, {}
    for line in lines:
        if not line.startswith(('CROWD_ENTRY ', 'CROWD_AUDIT ')):
            continue
        try:
            row = {key: int(value) for key, value in (part.split('=', 1) for part in line.split()[1:])}
            frame = row.pop('frame')
            audit = line.startswith('CROWD_AUDIT ')
            keys = ('expected', 'verified', 'visible', 'unknown', 'errors') if audit else (
                'eligible', 'queries', 'issued', 'ready', 'hidden', 'bounded', 'candidates', 'skipped', 'retained', 'errors')
            values = {key: row[key] for key in keys}
        except (KeyError, ValueError) as error:
            raise ValueError('Missing crowd entry counters') from error
        if min(values.values()) < 0 or values['errors']:
            raise ValueError(f'Invalid crowd entry counters at frame {frame}')
        if audit:
            if (mode != 'verify' or values['visible'] or values['unknown'] or
                    values['expected'] != values['verified']):
                raise ValueError(f'Unsafe crowd entry decision at frame {frame}')
        elif (not values['retained'] <= values['skipped'] <= values['candidates'] <= values['hidden']
              <= values['ready'] <= values['issued'] <= 8 * values['queries'] or
              values['queries'] > values['issued'] or values['candidates'] > values['bounded'] or
              values['bounded'] > values['eligible'] or
              values['skipped'] != (values['candidates'] if mode == 'cull' else 0)):
            raise ValueError(f'Inconsistent crowd entry counters at frame {frame}')
        if not timing['first_present'] <= frame <= timing['last_present']:
            continue
        frames = tested if audit else seen
        if frame in frames:
            raise ValueError('Duplicate crowd entry frame')
        frames[frame] = values['expected' if audit else 'candidates']
        totals.update(values)
    if mode == 'verify' and tested != {frame: n for frame, n in seen.items() if n and frame % 13 == 3}:
        raise ValueError('Missing or incomplete crowd entry audit')
    if not totals['candidates'] or (mode == 'verify' and not totals['verified']):
        raise ValueError('No crowd entry coverage in the timed window')
    return {'mode': mode, 'frames': len(seen), 'audit_frames': len(tested),
            'total': dict(totals), 'skipped_fraction': totals['skipped'] / totals['eligible']}


def model_packet_report(lines, timing, mode):
    """Require one ordinary local-light submission per eligible game draw."""
    first, last = timing['first_present'], timing['last_present']
    if 'OFFSCREEN private client hidden HAL host ready=1' not in lines:
        raise ValueError('Missing offscreen native D3D9 host')
    seen, totals = set(), Counter()
    for line in lines:
        if not line.startswith('M2_PACKET '):
            continue
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame, active = int(row['frame']), int(row['active'])
            counts = {key: int(row[key]) for key in ('proposed', 'verified', 'direct', 'conflicts')}
        except (KeyError, ValueError) as error:
            raise ValueError('Incomplete opaque model counters') from error
        if counts['conflicts'] or min(counts.values()) < 0:
            raise ValueError(f'Unsafe opaque model submission at frame {frame}')
        if not first <= frame <= last:
            continue
        expected = mode == 'submit' or (mode == 'rotate' and (frame // 16) % 2 == 1)
        if (frame in seen or active != expected or
                counts['verified'] != (counts['proposed'] if mode == 'verify' else 0) or
                counts['direct'] != (counts['proposed'] if active else 0) or
                (not active and mode != 'verify' and counts['proposed'])):
            raise ValueError(f'Inconsistent opaque model counters at frame {frame}')
        seen.add(frame)
        totals.update(counts)
        totals['active_frames'] += active
    if len(seen) != last - first + 1 or not totals['proposed']:
        raise ValueError('Incomplete opaque model coverage')
    return {'mode': mode, 'frames': len(seen), 'total': dict(totals)}


def m2_admission_pairs(intervals, candidate='skip'):
    """Use complete 32-frame pairs. Discard three transition intervals per arm."""
    data = dict(intervals)
    if not data or len(data) != len(intervals):
        raise ValueError('Missing or duplicate M2 intervals')
    pairs = []
    for frame in range((min(data) + 31) // 32 * 32, max(data) - 30, 32):
        block = [data.get(i, 0) for i in range(frame, frame + 32)]
        if any(not math.isfinite(ms) or ms <= 0 for ms in block):
            raise ValueError('Incomplete M2 timing pair')
        pairs.append((mean(block[3:16]), mean(block[19:32])))
    if not pairs:
        raise ValueError('No complete M2 timing pairs')
    return {'pairs': len(pairs), 'intervals_per_arm': len(pairs) * 13,
            'control_ms': mean(a for a, _ in pairs), candidate + '_ms': mean(b for _, b in pairs),
            candidate + '_wins': sum(b < a for a, b in pairs)}


ENGINE_SWITCHES = {
    'M2 particle step': 'NORTHLIGHT_PARTICLE_STEP',
    'M2 particle quads': 'NORTHLIGHT_PARTICLE_QUADS',
    'M2 palette': 'NORTHLIGHT_M2_PACK',
    'M2 workers': 'NORTHLIGHT_M2_PARALLEL',
    'M2 sort': 'NORTHLIGHT_M2_SORT',
    'CROWD lighting': 'NORTHLIGHT_CROWD_LIGHTS',
}


def engine_overrides(mode):
    if mode == 'original':
        return dict.fromkeys(ENGINE_SWITCHES.values(), '0')
    if mode in ('pipeline-audit', 'pipeline-rotate'):
        return {'NORTHLIGHT_PARTICLE_GROUPS': mode}
    if mode in ('groups-audit', 'groups-rotate'):
        return {'NORTHLIGHT_PARTICLE_GROUPS': mode.split('-')[1]}
    if mode in ('heads-audit', 'heads-rotate'):
        return {'NORTHLIGHT_PARTICLE_QUADS': mode.split('-')[1]}
    if mode in ('lights-audit', 'lights-rotate'):
        return {'NORTHLIGHT_CROWD_LIGHTS': 'parallel-audit' if mode == 'lights-audit' else 'rotate'}
    if mode == 'step-off':
        return {'NORTHLIGHT_PARTICLE_STEP': '0'}
    if mode == 'step-audit':
        return {'NORTHLIGHT_PARTICLE_STEP': 'audit'}
    return {}


X86_SIMD_LEVELS = ('sse2', 'ssse3', 'sse4.1', 'avx', 'avx2')


def cache_placement_evidence(lines, requested):
    """Match the two masks before accepting an explicit scheduling comparison."""
    masks = set()
    for line in lines:
        if not line.startswith('CSTREAM preferred L3 '):
            continue
        match = re.fullmatch(r'CSTREAM preferred L3 mask=(0x[0-9a-f]+) scope=process-default laneMask=(0x[0-9a-f]+)', line.strip())
        if not match:
            raise ValueError('Missing CPU set mask details')
        masks.add(tuple(int(v, 16) for v in match.groups()))
    if len(masks) != 1:
        raise ValueError('Missing or inconsistent CPU set masks')
    workers, lanes = masks.pop()
    if requested == 'replay':
        # Only replay receives a subset. Its complement must contain CPU 0
        # and at most one non-adjacent sibling on the same core.
        excluded = workers ^ lanes
        width = bin(excluded).count('1')
        valid = (not (lanes & ~workers) and excluded & 1 and width in (1, 2)
                 and bin(workers).count('1') >= 8 * width)
    else:
        valid = (requested in ('shared', 'split') and not (workers & lanes)
                 and bin(lanes).count('1') == (2 if requested == 'split' else 0))
    if not workers or not valid:
        raise ValueError(f'Unexpected CPU set masks for {requested}')
    return {'requested': requested, 'worker_mask': hex(workers), 'lane_mask': hex(lanes)}


def simd_evidence(lines, requested):
    """Check the effective process ceiling even when a guest masks host features."""
    choices = set()
    for line in lines:
        if line.startswith('CPU SIMD available='):
            match = re.fullmatch(r'CPU SIMD available=(\S+) selected=(\S+)', line.strip())
            if not match:
                raise ValueError('Malformed CPU SIMD report')
            choices.add(match.groups())
    if len(choices) != 1:
        raise ValueError('Missing or inconsistent CPU SIMD reports')
    available, selected = choices.pop()
    maximum = X86_SIMD_LEVELS.index(available)
    cap = {'auto': available, 'baseline': 'sse2'}.get(requested, requested)
    expected = X86_SIMD_LEVELS[min(maximum, X86_SIMD_LEVELS.index(cap))]
    if selected != expected:
        raise ValueError(f'Expected CPU SIMD {expected}, got {selected}')
    return dict(requested=requested, available=available, selected=selected)


def engine_evidence(lines, mode):
    """Reject silent fallbacks and old DLLs in controlled engine comparisons."""
    switches = engine_overrides(mode)
    states = {}
    for name, flag in ENGINE_SWITCHES.items():
        enabled = switches.get(flag) != '0'
        marker = 'packedGrid=' + str(int(enabled)) if name == 'CROWD lighting' else (
            'status=active' if enabled else 'status=disabled')
        if not any(line.startswith(name + ' ' + marker + ' ') for line in lines):
            raise ValueError(f'Expected {name} {marker} in engine mode {mode}')
        states[name] = enabled
    evidence = {'mode': mode, 'active': states}
    if mode in ('groups-audit', 'groups-rotate', 'pipeline-audit', 'pipeline-rotate'):
        if not any(line.startswith('M2 emitter groups status=active motion=1 ') for line in lines):
            raise ValueError('Missing emitter group hook')
        samples = [dict(token.split('=', 1) for token in line.split() if '=' in token)
                   for line in lines if line.startswith('PARTICLE_GROUPS ')]
        if (not samples or any(r.get('errors') != '0' or int(r.get('audit', -1)) != int(mode.endswith('-audit'))
                               for r in samples)):
            raise ValueError('Missing or divergent emitter group results')
        if mode.startswith('pipeline-'):
            if any(r.get('pipeline') != '1' or not 0 <= int(r.get('prepared', -1)) <= int(r.get('frozen', -1))
                   or int(r.get('offloaded', -1)) != int(r['prepared']) or int(r.get('late', -1)) < 0
                   for r in samples):
                raise ValueError('Missing or divergent particle pipeline counters')
            evidence['frozen'] = sum(int(r['frozen']) for r in samples)
            evidence['late_lists'] = sum(int(r['late']) for r in samples)
        if mode.endswith('-audit'):
            if any(int(r.get('verified', -1)) != int(r.get('prepared', -2)) for r in samples):
                raise ValueError('Missing geometry comparisons')
            evidence['verified'] = sum(int(r['verified']) for r in samples)
            evidence['offloaded'] = sum(int(r['offloaded']) for r in samples)
            if not 0 < evidence['offloaded'] <= evidence['verified']:
                raise ValueError('No verified worker geometry')
            if any(int(r.get('motionVerified', -1)) != int(r.get('motion', -2)) for r in samples):
                raise ValueError('Missing motion comparisons')
            evidence['motion_verified'] = sum(int(r['motionVerified']) for r in samples)
            evidence['motion_workers'] = sum(int(r['motionWorkers']) for r in samples)
            if not 0 < evidence['motion_workers'] <= evidence['motion_verified']:
                raise ValueError('No verified worker motion')
    if mode == 'step-audit':
        rows = [dict(token.split('=', 1) for token in line.split() if '=' in token)
                for line in lines if line.startswith('PARTICLE_STEP ')]
        if (not rows or any(int(r.get('mismatches', -1)) != 0 for r in rows)
                or min(int(rows[-1].get(k, 0)) for k in ('particles', 'expired', 'pairs')) <= 0):
            raise ValueError('Missing or divergent native particle step comparisons')
        evidence['cumulative'] = rows[-1]
    if mode == 'heads-audit':
        rows = [dict(token.split('=', 1) for token in line.split() if '=' in token)
                for line in lines if line.startswith('M2 particles calls=')]
        if (not rows or any(int(r.get('mismatches', -1)) != 0 for r in rows)
                or not 0 < int(rows[-1].get('paired', 0)) <= int(rows[-1].get('headCalls', 0))
                or any(not 0 < float(rows[-1].get(k, 0)) < math.inf for k in ('scalarNs', 'pairedNs'))):
            raise ValueError('Missing or divergent native particle vertex comparisons')
        evidence['cumulative'] = rows[-1]
    if mode == 'lights-audit':
        rows = [dict(token.split('=', 1) for token in line.split() if '=' in token)
                for line in lines if line.startswith('M2_LIGHT_AUDIT ')]
        if (not rows or any(line.startswith('M2_LIGHT_AUDIT_FAILED') for line in lines)
                or any(int(r.get('mismatches', -1)) != 0 for r in rows)
                or min(int(rows[-1].get(k, 0)) for k in ('checks', 'offloaded')) <= 0
                or not 0 < int(rows[-1].get('forwarded', 0)) < int(rows[-1].get('candidates', 0))):
            raise ValueError('Missing or divergent parallel light comparisons')
        evidence['cumulative'] = rows[-1]
    return evidence


def particle_head_comparison(lines, timing, intervals):
    return producer_comparison(lines, timing, intervals, lights=False)


def upload_comparison(lines, timing, intervals, mode):
    """Measure the extra upload path independently of REPLAY_WORK counters."""
    samples = {}
    for line in lines:
        if not line.startswith('M2_UPLOADS '):
            continue
        row = dict(part.split('=', 1) for part in line.split()[1:] if '=' in part)
        frame, active, copies, size = (int(row.get(k, -1)) for k in ('frame', 'active', 'copies', 'bytes'))
        expected = int(mode == 'on' or 16 <= frame % 64 < 48)
        if (frame < 0 or frame in samples or frame % 16 != 8 or active != expected or copies < 0
                or size < 64 * copies or bool(size) != bool(copies) or (not active and copies)):
            raise ValueError('Inconsistent fused upload evidence')
        samples[frame] = (copies, size)
    first, last = timing['first_present'], timing['last_present']
    frames = range(first + (8 - first) % 16, last + 1, 16)
    if not frames or any(i not in samples for i in frames) or not any(samples[i][0] for i in frames):
        raise ValueError('Incomplete fused upload evidence')
    result = dict(mode=mode, samples=len(frames), copies=sum(samples[i][0] for i in frames),
                  bytes=sum(samples[i][1] for i in frames))
    if mode == 'on':
        return result
    times = dict(intervals)
    blocks = []
    for i in range(first + (-first) % 64, last - 62, 64):
        if any(j not in times or not math.isfinite(times[j]) or times[j] <= 0 for j in range(i, i + 64)):
            raise ValueError('Incomplete fused upload timing')
        # Use the same inner twelve intervals of each sixteen-frame block.
        control, fused = (sum(times[i + offset + k] for offset in offsets for k in range(3, 15)) / 24
                          for offsets in ((0, 48), (16, 32)))
        blocks.append(dict(first=i, control_ms=control, fused_ms=fused))
    if not blocks:
        raise ValueError('No complete fused upload cycle')
    result['cycles'] = blocks
    return result


def device_release_evidence(lines):
    """Check reference counts at the last proxy release in a private DXVK client."""
    live, closing, released = set(), set(), []
    for line in lines:
        if not line.startswith('DEVICE lifetime event='):
            continue
        fields = dict(re.findall(r'(\w+)=([\w-]+)', line))
        event = fields.get('event')
        if event not in ('create', 'destroy-begin', 'destroy-end'):
            continue
        device = int(fields.get('id', -1))
        if device <= 0:
            raise ValueError('Missing DXVK device identity')
        if event == 'create':
            if device in live or device in released:
                raise ValueError('Duplicate DXVK device creation')
            live.add(device)
        elif event == 'destroy-begin':
            if device not in live or device in closing:
                raise ValueError('Unexpected DXVK device destruction')
            closing.add(device)
            continue
        else:
            if device not in closing:
                raise ValueError('Missing start of DXVK device destruction')
            references = int(fields.get('backendReleaseCount', -1))
            if references != 0:
                raise ValueError(f'DXVK device {device} reported backendReleaseCount={references} during teardown')
            live.remove(device)
            closing.remove(device)
            released.append(device)
        if int(fields.get('live', -1)) != len(live):
            raise ValueError('Inconsistent live DXVK device count')
    if not released or live:
        raise ValueError('Incomplete DXVK device lifetime log')
    return {'released': released, 'live': 0, 'backend_references': 0}


def capture_audit_evidence(lines, timing):
    """Check both CPU shortcuts against the reference on the same live draws."""
    result = {}
    for prefix, field in (('M2_INDEX_BUDGET', 'predicted'), ('PARTICLE_MATERIAL', 'planned')):
        samples = {}
        for line in lines:
            if not line.startswith(prefix + ' '):
                continue
            row = {k: int(v) for k, v in (part.split('=', 1) for part in line.split() if '=' in part)}
            frame = row.get('frame', -1)
            if (frame < 0 or frame % 16 != 15 or frame in samples or row.get('errors') != 0
                    or row.get('active') != 1 or row.get('checked', -1) < 0 or row['checked'] != row.get(field)):
                raise ValueError(f'Invalid {prefix} capture audit')
            samples[frame] = row['checked']
        first = timing['first_present']
        frames = range(first + (15 - first % 16), timing['last_present'] + 1, 16)
        if not frames or any(i not in samples for i in frames) or not sum(samples[i] for i in frames):
            raise ValueError(f'Incomplete {prefix} capture audit')
        result[prefix] = {'samples': len(frames), 'checked': sum(samples[i] for i in frames)}
    return result


def producer_comparison(lines, timing, intervals, *, lights, groups=False):
    """Match producer work and queue waits to the same complete Present pairs."""
    prefix, arm, done, total = (('M2_LIGHT_WORK ', 'parallel', 'prepared', 'roots') if lights else
                                ('PARTICLE_HEADS ', 'paired', 'particles', 'eligible'))
    if groups:
        prefix, arm, done, total = 'PARTICLE_GROUPS ', 'parallel', 'prepared', 'eligible'
    samples = {}
    for line in lines:
        if not line.startswith(prefix):
            continue
        row = {k: int(v) for k, v in (token.split('=', 1) for token in line.split() if '=' in token)}
        frame = row.get('frame', -1)
        if frame < 0 or frame % 16 != 15 or row.get(arm) != int(bool(frame & 16)):
            raise ValueError('Invalid producer comparison mode')
        if not timing['first_present'] <= frame <= timing['last_present']:
            continue
        if (frame in samples or row.get('frames') != 13
                or not 0 <= row.get(done, -1) <= row.get(total, -1)
                or bool(row[done]) != bool(frame & 16) or not row[total]
                or not 0 <= row.get('waitNs', -1) <= row.get('elapsedNs', -1) or not row['elapsedNs']):
            raise ValueError('Missing or inconsistent producer work')
        row['work_ms'] = (row['elapsedNs'] - row['waitNs']) / 13e6
        if groups:
            if (not 0 < row.get('geometryNs', 0) <= row['elapsedNs'] or row.get('errors') != 0
                    or row.get('audit') != 0 or row.get('verified') != 0
                    or any(not 0 <= row.get(k, -1) <= row[done] or bool(row[k]) != bool(row[arm])
                           for k in ('offloaded', 'emitters', 'waves'))):
                raise ValueError('Missing emitter group work or invalid timing')
            if (not 0 < row.get('animationNs', 0) <= row['elapsedNs'] or row.get('motionVerified') != 0
                    or not 0 <= row.get('motionWorkers', -1) <= row.get('motion', -1)
                    or any(bool(row[k]) != bool(row[arm]) for k in ('motion', 'motionWorkers'))):
                raise ValueError('Missing emitter motion work or invalid timing')
            row['geometry_ms'] = row['geometryNs'] / 13e6
            row['animation_ms'] = row['animationNs'] / 13e6
        if lights:
            if (not 0 < row.get('lightNs', 0) <= row['elapsedNs'] or row.get('offloaded', -1) < 0
                    or bool(row['offloaded']) != bool(row[arm]) or row['offloaded'] > row[total]):
                raise ValueError('Missing parallel lighting work or invalid timing')
            row['light_ms'] = row['lightNs'] / 13e6
        samples[frame] = row
    result = m2_admission_pairs(intervals, arm)
    first = (min(i for i, _ in intervals) + 31) // 32 * 32
    required = [first + 16 * i + 15 for i in range(2 * result['pairs'])]
    if not all(i in samples for i in required):
        raise ValueError('Incomplete producer comparison')
    result['samples'] = [samples[i] for i in required]
    ordinary = [samples[i]['work_ms'] for i in required[::2]]
    paired = [samples[i]['work_ms'] for i in required[1::2]]
    result[arm + '_work_ms'] = mean(paired)
    result.update(control_work_ms=mean(ordinary),
                  work_wins=sum(b < a for a, b in zip(ordinary, paired)))
    return result


def geometry_comparison(lines, timing, intervals, mode):
    """Match both ends of a buffer handoff at the same stream ordinal."""
    arms = {}
    audit = mode == 'audit'
    for line in lines:
        if not line.startswith('GEOMETRY_SHARE '):
            continue
        row = {k: int(v) for k, v in (token.split('=', 1) for token in line.split() if '=' in token)}
        frame, lane = row.get('frame', -1), row.get('producer')
        expected = audit or bool(frame & 16)
        if (row.get('errors') != 0 or row.get('audit') != int(audit) or row.get('active') != int(expected)
                or lane not in (0, 1) or frame < 0 or frame % 16 != 15):
            raise ValueError('Invalid geometry handoff or different replay bytes')
        if not timing['first_present'] <= frame <= timing['last_present']:
            continue
        if (frame, lane) in arms:
            raise ValueError('Duplicate geometry handoff sample')
        arms[frame, lane] = row
    if not arms:
        raise ValueError('No geometry handoff samples')
    stride = 16 if audit else 32
    first = (min(i for i, _ in intervals) + stride - 1) // stride * stride
    count = (max(i for i, _ in intervals) + 1 - first) // stride
    if count < 1:
        raise ValueError('No complete geometry blocks')
    result = {} if audit else m2_admission_pairs(intervals, 'shared')
    samples = []
    for frame in range(first + 15, first + count * stride, 16):
        game, replay = arms.get((frame, 1)), arms.get((frame, 0))
        if not game or not replay:
            raise ValueError('Incomplete geometry handoff comparison')
        if (not 0 <= game.get('waitNs', -1) <= game.get('elapsedNs', -1) or not game['elapsedNs']
                or not 0 <= game.get('inlineSaved', -1) <= game.get('bytes', -1)
                or not 0 <= replay.get('shared', -1) <= game['bytes']
                or not 0 <= replay.get('loans', -1) <= game.get('refs', -1)
                or any(bool(value) != bool(game['active']) for value in
                       (game['inlineSaved'], replay['shared'], replay['loans']))
                or (audit and replay.get('checked', 0) <= 0)):
            raise ValueError('Missing or inconsistent geometry work')
        samples.append(dict(frame=frame, active=game['active'], bytes=game['bytes'],
                            inline_saved=game['inlineSaved'], shared=replay['shared'], loans=replay['loans'],
                            restored=game['restored'] + replay['restored'], demand=replay['demand'],
                            checked=game['checked'] + replay['checked'], wait_ms=game['waitNs'] / 13e6,
                            work_ms=(game['elapsedNs'] - game['waitNs']) / 13e6))
    result.update(mode=mode, samples=samples)
    return result


def replay_comparison(lines, timing, intervals, mode, verify=False):
    """Require actual replay work in the selected experiment."""
    shaders = mode in ('shaders', 'shader-rotate')
    batch = mode in ('batch', 'batch-rotate', 'instances', 'instances-rotate', 'direct', 'direct-rotate')
    direct = mode in ('direct', 'direct-rotate')
    physical = mode in ('instances', 'instances-rotate')
    rotate = mode in ('rotate', 'shader-rotate', 'batch-rotate', 'instances-rotate', 'direct-rotate')
    samples = {}
    for line in lines:
        if not line.startswith('REPLAY_WORK '):
            continue
        try:
            row = {key: int(value) for key, value in
                   (field.split('=', 1) for field in line.split()[1:] if '=' in field)}
            frame = row['frame']
            active = int(not rotate or bool(frame & 16))
            if (frame % 16 != 8 or row['active'] != active or row.get('shaders', 0) != int(shaders)
                    or row.get('batch', 0) != int(batch) or ((shaders or batch) and row['uploads'])
                    or not 0 <= row['hits'] <= row['probes'] or row['uploads'] < 0
                    or row['bytes'] < 64 * row['uploads'] or (row['bytes'] and not row['uploads'])
                    or (not active and not (physical or direct) and (row['probes'] or row['uploads']))):
                raise ValueError('Inconsistent replay work counters')
            if batch and (not 0 <= row['starts'] <= row['probes'] - row['hits']
                          or row['checked'] != (row['hits'] if verify else 0)
                          or not 3 * row['hits'] <= row['savedSets'] <= 20 * row['hits']
                          or (not row['hits'] and row['longest'])
                          or (row['hits'] and row['longest'] < 2)):
                raise ValueError('Inconsistent model batch counters')
            if direct or physical:
                # The physical comparison keeps direct preparation in both arms.
                count = row['direct'] if direct else row.get('direct', 0)
                if not 0 <= count <= (row['hits'] if physical or active else 0):
                    raise ValueError('Inconsistent direct M2 submissions')
            elif row.get('direct', 0):
                raise ValueError('Unexpected direct M2 submissions')
        except KeyError as error:
            raise ValueError('Incomplete replay work counters') from error
        if timing['first_present'] <= frame <= timing['last_present']:
            if frame in samples:
                raise ValueError('Duplicate replay work sample')
            samples[frame] = row
    if not any(row['hits'] and (batch or shaders or row['uploads']) for row in samples.values()):
        raise ValueError('No confirmed replay work in the timed window')
    if direct and not any(row['direct'] for row in samples.values()):
        raise ValueError('No confirmed direct M2 submissions')
    if physical:
        # Both halves keep the opaque state batch. Only physical instancing rotates.
        instances = {}
        for line in lines:
            if not line.startswith('M2_INSTANCES '):
                continue
            try:
                entry = {k: int(v) for k, v in (s.split('=', 1) for s in line.split()[1:] if '=' in s)}
                frame = entry['frame']
                saved, issued, drained = entry['saved'], entry['batches'], entry['drained']
                if (entry['failures'] or min(entry.values()) < 0 or saved < issued or bool(saved) != bool(issued)
                        or entry['queued'] != saved + issued + drained or entry['queued'] > entry['candidates']
                        or (issued and not 2 <= entry['peak'] <= saved + 1)
                        or (not issued and entry['peak'])
                        or entry['verified'] != (saved + issued if verify else 0)
                        or max(entry['poses'], entry['lights']) > (saved if verify else 0)):
                    raise ValueError('Inconsistent physical M2 submissions')
                if timing['first_present'] <= frame <= timing['last_present']:
                    if (frame in instances or frame not in samples or samples[frame]['active'] != entry['active']
                            or not 0 <= entry['candidates'] - entry.get('normalOnly', 0) <= samples[frame]['hits']
                            or (not entry['active'] and entry['candidates'])):
                        raise ValueError('Unmatched M2 instancing sample')
                    instances[frame] = entry
            except KeyError as error:
                raise ValueError('Incomplete physical M2 submissions') from error
        if instances.keys() != samples.keys() or not any(e['saved'] for e in instances.values()):
            raise ValueError('No confirmed reduction in physical M2 submissions')
        for frame, entry in instances.items():
            samples[frame]['instances'] = entry
    result = {'mode': mode, 'samples': list(samples.values())}
    if rotate:
        result.update(m2_admission_pairs(intervals, 'fast'))
        for start in range((intervals[0][0] + 31) // 32 * 32, intervals[-1][0] - 30, 32):
            if start + 8 not in samples or start + 24 not in samples:
                raise ValueError('Missing replay work sample in timing pair')
    return result


def check_model_batches(receiver_comparison, replay_comparison):
    receivers = {row['frame']: row for row in receiver_comparison['samples']}
    together = receiver_comparison['mode'] == 'rotate'
    if together and (replay_comparison['mode'] != 'direct-rotate' or
                     receivers.keys() != {r['frame'] for r in replay_comparison['samples']}):
        raise ValueError('The full opaque model comparison requires matching rotation samples')
    for row in replay_comparison['samples']:
        receiver = receivers.get(row['frame'])
        if (not receiver or row['probes'] > receiver['combined'] or row['starts'] > receiver['parked']
                or (together and row['active'] != receiver['active'])):
            raise ValueError('Model batches require matching physical receiver draws')


def receiver_comparison(lines, timing, intervals, mode):
    """Reject missing or inconsistent plans and unsuccessful binding checks."""
    samples = {}
    for line in lines:
        if not line.startswith('M2_RECEIVER '):
            continue
        try:
            row = {key: int(value) for key, value in
                   (field.split('=', 1) for field in line.split()[1:] if '=' in field)}
            frame = row['frame']
            active = int(mode != 'rotate' or bool(frame & 16))
            if row['active'] != active or row['audit'] != int(mode == 'audit'):
                raise ValueError('Unexpected M2 receiver mode')
            if (row['failures'] or not 0 <= row['shadows'] <= row['materials']
                    or not 0 <= row['ready'] <= row['candidates']
                    or row['combined'] != (0 if mode == 'audit' else row['ready'])
                    or not 0 <= row['reused'] <= row['camera']
                    or not 0 <= row['claimed'] <= row['combined']
                    or not 0 <= row['parked'] <= row['combined']
                    or row['verified'] != (row['ready'] if mode in ('audit', 'verify') else 0)
                    or (not active and (row['materials'] or row['candidates']))):
                raise ValueError('M2 receiver binding or submission mismatch')
        except KeyError as error:
            raise ValueError('Incomplete M2 receiver counters') from error
        if timing['first_present'] <= frame <= timing['last_present']:
            if frame in samples:
                raise ValueError('Duplicate M2 receiver sample')
            samples[frame] = row
    if not any(row['ready'] for row in samples.values()):
        raise ValueError('No eligible M2 receiver in the timed window')
    result = {'mode': mode, 'samples': list(samples.values())}
    if mode == 'rotate':
        if not any(not row['active'] for row in samples.values()):
            raise ValueError('Missing M2 receiver control frames')
        result.update(m2_admission_pairs(intervals, 'combined'))
    return result


def model_producer_comparison(lines, timing, intervals, mode):
    """Check every measured frame. Count saved queue records separately from draws."""
    first, last = timing['first_present'], timing['last_present']
    samples = {}
    counts = ('eligible', 'grouped', 'lighting', 'material', 'shaders', 'submitted', 'joined', 'uploads', 'draws', 'checked')
    try:
        for line in lines:
            if not line.startswith('M2_PRODUCER '):
                continue
            row = {key: int(value) for key, value in (field.split('=', 1) for field in line.split()[1:])}
            i = row['frame']
            if i < first or i > last:
                continue
            active = mode == 'verify' or (i // 16 + 1) & 2 != 0
            audit = mode == 'verify' or i % 16 == 2
            if (i in samples or row['failed'] or row['active'] != active or row['audit'] != audit
                    or any(v < 0 for v in row.values()) or row['draws'] != row['eligible']
                    or row['checked'] != (row['draws'] if audit else 0)
                    or not row['joined'] <= row['submitted'] <= row['grouped'] <= row['draws']
                    or not row['material'] <= row['lighting'] <= row['grouped']
                    or row['shaders'] > row['grouped'] or row['waits'] > row['elapsed']
                    or (not active and any(row[k] for k in counts))):
                raise ValueError(f'Invalid M2 producer proof at frame {i}')
            samples[i] = row
    except (KeyError, TypeError) as exc:
        raise ValueError('Incomplete M2 producer proof') from exc
    if set(samples) != set(range(first, last + 1)):
        raise ValueError('Missing M2 producer frames')
    totals = {k: sum(r[k] for r in samples.values()) for k in counts}
    if not all(totals[k] for k in ('submitted', 'joined', 'uploads', 'checked')):
        raise ValueError('No verified M2 producer packets')
    result = {'mode': mode, 'frames': len(samples), 'totals': totals}
    if mode == 'verify':
        return result
    # ABBA blocks. Offset two replays the reference setters and verifies
    # all poses. Exclude it and the transition frames on both sides.
    times = dict(intervals)
    cycles = []
    for start in range((first + 63) // 64 * 64, last - 62, 64):
        cycle = {}
        for active, name in enumerate(('control', 'producer')):
            frames = [i for i in range(start, start + 64) if samples[i]['active'] == active and 4 <= i % 16 < 14]
            if any(i not in times for i in frames):
                raise ValueError('Missing M2 producer intervals')
            rows = [samples[i] for i in frames]
            values = {k: mean(r[k] for r in rows) for k in counts}
            if active and not values['joined']:
                raise ValueError('M2 producer inactive during timing')
            values.update(present_ms=mean(times[i] for i in frames),
                          producer_ms=mean((r['elapsed'] - r['waits']) / 1e6 for r in rows),
                          wait_ms=mean(r['waits'] / 1e6 for r in rows),
                          replay_ms=mean(r['replay'] / 1e6 for r in rows))
            cycle[name] = values
        cycles.append(cycle)
    if len(cycles) < 2:
        raise ValueError('Insufficient complete M2 producer cycles')
    result['cycles'] = cycles
    return result


def packed_instance_issues(replay, mode):
    """Count raw issues at both submission sites on the same sampled frames."""
    arms = {'packed': []}
    if mode == 'rotate':
        arms['control'] = []
    for sample in replay['samples']:
        row = sample['instances']
        packed = mode != 'rotate' or 16 <= row['frame'] % 64 < 48
        if (row.get('scalarIssues', 0) <= 0 or row.get('paletteIssues') != row['batches'] + row['drained']
                or (not packed and (row['candidates'] or row['saved']))):
            raise ValueError('Unconfirmed or misaligned physical draw counts')
        arms['packed' if packed else 'control'].append(row)
    if not all(arms.values()) or not any(r['saved'] for r in arms['packed']):
        raise ValueError('No paired physical draw evidence')
    return {name: {'samples': len(rows),
                   'mean_issues': mean(r['scalarIssues'] + r['paletteIssues'] for r in rows),
                   'mean_saved': mean(r['saved'] for r in rows),
                   'mean_batches': mean(r['batches'] for r in rows)}
            for name, rows in arms.items()}


def draw_packet_comparison(lines, timing, intervals, mode):
    """Distinguish physical queue records from the API calls encoded in them."""
    first, last = timing['first_present'], timing['last_present']
    samples, game, replay = {}, {}, {}
    for line in lines:
        if not line.startswith(('DRAW_PACKET ', 'PACKET_CPU ')):
            continue
        row = dict(field.split('=', 1) for field in line.split()[1:] if '=' in field)
        frame = int(row.get('frame', -1))
        if not first <= frame <= last:
            continue
        if line.startswith('DRAW_PACKET '):
            target = samples
            keys = ('mode', 'commands', 'packets', 'ops', 'indexed', 'quads', 'uploads', 'rows')
        else:
            target = {'game': game, 'replay': replay}.get(row.get('thread'))
            keys = ('ticks', 'cycles')
        if target is None or frame in target or any(k not in row for k in keys):
            raise ValueError('Missing or duplicate draw packet counters')
        target[frame] = {k: int(row[k]) for k in keys}
        if any(v < 0 for v in target[frame].values()):
            raise ValueError('Negative draw packet counter')
    for i, row in samples.items():
        enabled = mode == 'packed' or 16 <= i % 64 < 48
        if (row['mode'] != int(enabled) or row['packets'] > row['ops'] or row['ops'] > 32 * row['packets']
                or row['quads'] > row['indexed'] or row['uploads'] > row['packets']
                or row['rows'] + row['indexed'] + row['uploads'] > row['ops'] or (not enabled and row['ops'])):
            raise ValueError('Inconsistent draw packet counters')
    if not any(r['ops'] > r['packets'] and r['indexed'] for r in samples.values()):
        raise ValueError('No indexed draw packets joined during measurement')
    result = {'mode': mode, 'samples': len(samples)}
    if mode == 'packed':
        result['mean_merged'] = mean(r['ops'] - r['packets'] for r in samples.values())
        return result
    times = dict(intervals)
    starts = list(range((first + 63) // 64 * 64, last - 62, 64))
    if not starts or len(times) != len(intervals):
        raise ValueError('Missing complete draw packet cycles or duplicate intervals')
    result['cycles'] = len(starts)
    for start in starts:
        for i in range(start, start + 64):
            if (i not in samples or i not in game or i not in replay or not math.isfinite(times.get(i, 0))
                    or times.get(i, 0) <= 0):
                raise ValueError('Incomplete draw packet cycle')
            if i != start and (samples[i]['commands'] < samples[i-1]['commands'] + samples[i]['packets']
                               or any(t[i][k] < t[i-1][k] for t in (game, replay) for k in ('ticks', 'cycles'))):
                raise ValueError('Draw packet cumulative counters went backwards')
    for active, label in enumerate(('control', 'packed')):
        # Keep the middle ten intervals of each block, outside the queue transition.
        frames = [i for start in starts for i in range(start, start + 64)
                  if 4 <= i % 16 < 14 and samples[i]['mode'] == active]
        commands = mean(samples[i]['commands'] - samples[i-1]['commands'] for i in frames)
        saved = mean(samples[i]['ops'] - samples[i]['packets'] for i in frames)
        arm = {'frames': len(frames), 'frame_ms': mean(times[i] for i in frames),
               'queue_records': commands, 'logical_commands': commands + saved}
        for thread, values in [('game', game), ('replay', replay)]:
            arm[thread + '_cpu_ms'] = mean(values[i]['ticks'] - values[i-1]['ticks'] for i in frames) / 10000
            arm[thread + '_mcycles'] = mean(values[i]['cycles'] - values[i-1]['cycles'] for i in frames) / 1e6
        if active:
            for key in ('indexed', 'quads', 'uploads', 'rows', 'packets'):
                arm[key] = mean(samples[i][key] for i in frames)
        result[label] = arm
    return result


def draw_batch_comparison(lines, timing, intervals, mode):
    """Separate producer packet counts from certified backend savings."""
    first, last = timing['first_present'], timing['last_present']
    producer, replay = {}, {}
    for line in lines:
        if not line.startswith(('DRAW_BATCH ', 'DRAW_BATCH_REPLAY ')):
            continue
        try:
            row = {key: int(value) for key, value in
                   (field.split('=', 1) for field in line.split()[1:] if '=' in field)}
            frame = row['frame']
            if line.startswith('DRAW_BATCH_REPLAY '):
                if row['failures'] or not 0 <= row['alpha'] <= row['saved'] <= row['queued']:
                    raise ValueError('Unsafe DrawBatch replay')
                target = replay
            else:
                active = mode == 'packed' or (mode == 'rotate' and bool(frame & 16))
                if (row['mode'] != int(active) or row['packets'] + row['joined'] != row['ordinary']
                        or min(row[k] for k in ('packets', 'joined', 'ordinary', 'uploads')) < 0
                        or (not active and (row['ordinary'] or row['uploads']))):
                    raise ValueError('Inconsistent DrawBatch producer counters')
                target = producer
        except KeyError as error:
            raise ValueError('Incomplete DrawBatch counters') from error
        if first <= frame <= last:
            if frame in target:
                raise ValueError('Duplicate DrawBatch sample')
            target[frame] = row
    if not replay:
        raise ValueError('Missing timed DrawBatch replay samples')
    evidence = {'mode': mode, 'producer': list(producer.values()), 'replay': list(replay.values())}
    if mode == 'rotate':
        if {s['mode'] for s in producer.values()} != {0, 1}:
            raise ValueError('Missing DrawBatch control or candidate')
        evidence.update(m2_admission_pairs(intervals, 'packed'))
    if mode != 'original' and not any(s['joined'] > 0 for s in producer.values()):
        raise ValueError('No DrawBatch packets joined in the timing window')
    return evidence


def material_run_comparison(lines, timing, intervals):
    """Require evidence that the benchmark DLL retained material state."""
    rows = []
    for line in lines:
        if not line.startswith('MATERIAL_RUN '):
            continue
        row = dict(part.split('=', 1) for part in line.split() if '=' in part)
        if int(row.get('failures', -1)) != 0:
            raise ValueError('M2 material state restoration failed')
        if timing['first_present'] <= int(row['frame']) <= timing['last_present']:
            rows.append((int(row['parked']), int(row['reused']), int(row['samplerReuses'])))
    if len(rows) < 2:
        raise ValueError('Missing timed M2 material samples')
    parked, reused, samplers = (last - first for first, last in zip(rows[0], rows[-1]))
    if not 0 < reused <= parked + 1 or samplers < 0:
        raise ValueError('Missing M2 material reuse in the timing window')
    return dict(m2_admission_pairs(intervals, 'retained'), parked=parked, reused=reused,
                sampler_reuses=samplers, restore_failures=0)


def m2_pose_report(lines, timing, mode):
    """Keep unknown reference bounds distinct from bit-exact comparisons."""
    first, last = timing['first_present'], timing['last_present']
    totals, seen = Counter(), set()
    keys = ('offered', 'compared', 'unknown', 'conflicts', 'reused', 'failed')
    if 'OFFSCREEN private client hidden HAL host ready=1' not in lines:
        raise ValueError('Missing offscreen native D3D9 host')
    for line in lines:
        if not line.startswith('M2_POSE '):
            continue
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame, active = int(row['frame']), int(row['active'])
            counts = {key: int(row[key]) for key in keys}
            counts['recovered'] = int(row.get('recovered', 0))
        except (KeyError, ValueError) as error:
            raise ValueError('Incomplete pose counters') from error
        if (counts['conflicts'] or counts['failed'] or min(counts.values()) < 0 or
                counts['recovered'] > counts['compared']):
            raise ValueError(f'Unsafe pose reuse at frame {frame}')
        if not first <= frame <= last:
            continue
        expected = mode == 'reuse' or (mode == 'rotate' and (frame // 16) % 2 == 1)
        if (frame in seen or active != expected or
                counts['reused'] != (counts['offered'] if active else 0) or
                counts['compared'] + counts['unknown'] != (counts['offered'] if mode == 'verify' else 0) or
                (not active and mode != 'verify' and counts['offered'])):
            raise ValueError(f'Inconsistent pose reuse at frame {frame}')
        seen.add(frame)
        totals.update(counts)
        totals['active_frames'] += active
    if (len(seen) != last - first + 1 or not totals['compared' if mode == 'verify' else 'reused'] or
            (mode == 'rotate' and totals['active_frames'] == len(seen))):
        raise ValueError('Incomplete pose window')
    return {'mode': mode, 'frames': len(seen), 'total': dict(totals)}


def m2_page_report(lines, timing, mode):
    """Track physical shadow draws, including the regular batching path."""
    first, last = timing['first_present'], timing['last_present']
    keys = ('packets', 'draws', 'planned', 'verified', 'batched', 'pages', 'hits', 'uploads', 'errors', 'weighted')
    controls, trials, seen = Counter(), Counter(), set()
    if 'OFFSCREEN private client hidden HAL host ready=1' not in lines:
        raise ValueError('Missing offscreen native D3D9 host')
    for line in lines:
        if not line.startswith('M2_PAGE '):
            continue
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame, active = int(row['frame']), int(row['active'])
            counts = {key: int(row[key]) for key in keys}
        except (KeyError, ValueError) as error:
            raise ValueError('Incomplete M2 page counters') from error
        if counts['errors'] or min(counts.values()) < 0:
            raise ValueError(f'Invalid M2 page at frame {frame}')
        if not first <= frame <= last:
            continue
        expected = mode == 'batch' or (mode == 'rotate' and (frame // 16) % 2 == 1)
        if (frame in seen or active != expected or counts['draws'] > counts['packets'] or
                counts['planned'] > counts['packets'] or counts['batched'] > counts['planned'] or
                counts['weighted'] > counts['planned'] or
                counts['verified'] != (counts['planned'] if mode == 'verify' else 0) or
                not active and (counts['batched'] or counts['hits'] or counts['uploads']) or
                counts['pages'] * 2 > counts['batched'] or counts['pages'] * 16 < counts['batched'] or
                counts['hits'] > counts['pages'] or counts['pages'] > counts['draws']):
            raise ValueError(f'Inconsistent M2 page counters at frame {frame}')
        seen.add(frame)
        arm = trials if active else controls
        arm.update(counts)
        arm['frames'] += 1
    if (len(seen) != last - first + 1 or
            not (controls['verified'] if mode == 'verify' else trials['batched']) or
            (mode == 'rotate' and not controls['packets'])):
        raise ValueError('Incomplete M2 page window')
    return {'mode': mode, 'frames': len(seen), 'control': dict(controls), 'trial': dict(trials)}


def m2_admission_report(lines, timing, mode):
    """Audit the normal-map gate against full material exits and handoffs."""
    first, last = timing['first_present'], timing['last_present']
    totals, seen = Counter(), set()
    keys = ('proposed', 'skipped', 'refused', 'other', 'conflicts')
    if 'OFFSCREEN private client hidden HAL host ready=1' not in lines:
        raise ValueError('Missing offscreen native D3D9 host')
    for line in lines:
        if not line.startswith('M2_ADMISSION '):
            continue
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame, active = int(row['frame']), int(row['active'])
            counts = {key: int(row[key]) for key in keys}
        except (KeyError, ValueError) as error:
            raise ValueError('Incomplete M2 admission counters') from error
        if counts['conflicts'] or min(counts.values()) < 0:
            raise ValueError(f'Unsafe M2 admission at frame {frame}')
        if not first <= frame <= last:
            continue
        expected = mode == 'skip' or (mode == 'rotate' and (frame // 16) % 2 == 1)
        if (frame in seen or active != expected or
                counts['skipped'] != (counts['proposed'] if active else 0) or
                counts['refused'] + counts['other'] != (counts['proposed'] if mode == 'verify' else 0)):
            raise ValueError(f'Inconsistent M2 admission at frame {frame}')
        seen.add(frame)
        totals.update(counts)
        totals['active_frames'] += active
    if (len(seen) != last - first + 1 or not totals['proposed'] or
            (mode == 'verify' and not totals['refused']) or
            (mode == 'rotate' and totals['active_frames'] == len(seen))):
        raise ValueError('Incomplete M2 admission window')
    return {'mode': mode, 'frames': len(seen), 'total': dict(totals)}


def crowd_plan_report(lines, timing):
    """Match worker results to the same frame's logical queries and retained casters."""
    entries, plans, totals = {}, {}, Counter()
    for line in lines:
        if not line.startswith(('CROWD_ENTRY ', 'CROWD_PLAN ')):
            continue
        is_plan = line.startswith('CROWD_PLAN ')
        keys = ('batches', 'sharedRoots', 'removedRects', 'poseTransfers', 'seededBounds') if is_plan else (
            'issued', 'queries', 'retained')
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame = int(row['frame'])
            if not timing['first_present'] <= frame <= timing['last_present']:
                continue
            values = {key: int(row[key]) for key in keys}
            edge = ('projected', 'edgeBoxes', 'edgeHits')
            if is_plan and any(key in row for key in edge):
                values.update({key: int(row[key]) for key in edge})
                if not values['edgeHits'] <= values['edgeBoxes'] <= values['projected']:
                    raise ValueError('Inconsistent edge coverage')
        except (KeyError, ValueError) as error:
            raise ValueError('Missing or inconsistent crowd plan counters') from error
        target = plans if is_plan else entries
        if frame in target or min(values.values()) < 0:
            raise ValueError(f'Invalid crowd plan counters at frame {frame}')
        target[frame] = values
    if entries.keys() != plans.keys():
        raise ValueError('Unmatched crowd plan frames')
    for frame, plan in plans.items():
        entry = entries[frame]
        if (plan['batches'] > entry['queries'] or plan['poseTransfers'] > entry['retained'] or
                max(plan['sharedRoots'], plan['removedRects']) > entry['issued'] - entry['queries'] or
                (not plan['batches'] and (plan['sharedRoots'] or plan['removedRects']))):
            raise ValueError(f'Inconsistent crowd plan counters at frame {frame}')
        totals.update(plan)
        totals['issued'] += entry['issued']
    if not totals['batches']:
        raise ValueError('No worker coverage in the timed window')
    return {'frames': len(plans), 'total': dict(totals),
            'removed_fraction': totals['removedRects'] / totals['issued']}


def early_crowd_visibility(lines, timing, *, packed=False):
    """Audit proposed camera skips against their actual GPU queries."""
    seen, totals = set(), Counter()
    keys = ('eligible', 'sampled', 'captured', 'bounded', 'projected', 'issued', 'ready',
            'hidden', 'contained', 'candidates', 'verified', 'visible', 'unknown',
            'errors', 'original', 'zero', 'projectedZero', 'queries', 'issueNs', 'checkNs', 'repeated')
    prefix = 'CROWD_PACKED ' if packed else 'CROWD_EARLY '
    for line in lines:
        if not line.startswith(prefix):
            continue
        try:
            row = dict(part.split('=', 1) for part in line.split()[1:])
            frame = int(row['frame'])
            if not timing['first_present'] <= frame <= timing['last_present']:
                continue
            data = {key: int(row[key]) for key in keys}
            data['deferred'] = int(row.get('deferred', 0))
            data['deferredProposals'] = int(row.get('deferredProposals', 0))
        except (KeyError, ValueError) as error:
            raise ValueError('Missing early crowd counters') from error
        if (frame in seen or min(data.values()) < 0 or data['captured'] > data['sampled'] or
                data['deferredProposals'] > data['deferred'] or
                data['original'] + data['deferred'] > data['sampled'] or
                data['candidates'] + data['deferredProposals'] > min(data['hidden'], data['contained']) or
                not data['queries'] <= data['issued'] <= data['queries'] * (8 if packed else 1) or
                not data['projected'] <= data['bounded'] <= data['sampled'] <= data['eligible'] or
                not data['candidates'] <= data['hidden'] <= data['ready'] <= data['issued'] or
                not data['candidates'] <= data['contained'] <= min(data['issued'], data['projected']) or
                not data['verified'] <= data['projectedZero'] <= data['zero'] <= data['original'] <= data['sampled'] or
                data['projectedZero'] > data['projected']):
            raise ValueError('Inconsistent early crowd counters')
        if data['visible'] or data['errors'] or data['unknown'] or data['verified'] != data['candidates']:
            raise ValueError(f'Unsafe or unverified early crowd decision at frame {frame}')
        totals.update(data)
        seen.add(frame)
    if not totals['sampled'] or not totals['issued'] or not totals['original']:
        raise ValueError('No early crowd query coverage in the timed window')
    return {'sampled_frames': len(seen), 'total': dict(totals),
            'mean_query_count': totals['queries'] / len(seen),
            'mean_issue_ms': totals['issueNs'] / (1e6 * len(seen)),
            'mean_check_ms': totals['checkNs'] / (1e6 * len(seen)),
            'verified_fraction': totals['verified'] / totals['sampled']}


def crowd_visibility(lines, timing):
    """Count sampled native submissions inside the timed interval, never characters."""
    kinds = ('opaque', 'alpha_test', 'blended_or_no_depth_write')
    totals = {kind: Counter() for kind in kinds}
    frames, checks = set(), set()
    readiness = {}
    for line in lines:
        if line.startswith('CROWD_QUERY_READY '):
            try:
                fields = dict(part.split('=', 1) for part in line.split()[1:])
                frame, delay, count, ready, zero = (int(fields[name]) for name in
                                                    ('frame', 'drawsLater', 'checks', 'ready', 'zero'))
            except (KeyError, ValueError) as error:
                raise ValueError('Missing crowd query timing counters') from error
            if not timing['first_present'] <= frame <= timing['last_present']:
                continue
            if (frame, delay) in checks or delay <= 0 or not 0 <= zero <= ready <= count:
                raise ValueError('Inconsistent crowd query timing counters')
            checks.add((frame, delay))
            readiness.setdefault(str(delay), Counter()).update(checks=count, ready=ready, zero=zero)
            continue
        if not line.startswith('CROWD_VISIBILITY '):
            continue
        row = dict(part.split('=', 1) for part in line.split()[1:])
        try:
            frame = int(row['frame'])
            if not timing['first_present'] <= frame <= timing['last_present']:
                continue
            kind = int(row['kind'])
            values = {key: int(row[key]) for key in ('draws', 'zero', 'tiny', 'triangles', 'rejectedTriangles',
                                                     'unknown', 'paired', 'depth', 'depthTriangles', 'other', 'reverse',
                                                     'bounded', 'boundedDepth')}
        except (KeyError, ValueError) as error:
            raise ValueError('Missing or invalid crowd visibility counters') from error
        if (row.get('stride') != '8' or not 0 <= kind < len(kinds) or (frame, kind) in frames or
                min(values.values()) < 0 or values['zero'] + values['tiny'] > values['draws'] or
                values['depth'] + values['other'] > values['zero'] or values['paired'] > values['draws'] or
                values['depth'] + values['other'] > values['paired'] or
                values['bounded'] > values['paired'] or values['boundedDepth'] > min(values['bounded'], values['depth']) or
                not values['depthTriangles'] <= values['rejectedTriangles'] <= values['triangles'] or values['reverse']):
            raise ValueError('Inconsistent crowd visibility counters')
        frames.add((frame, kind))
        totals[kinds[kind]].update(values)
    combined = Counter()
    for counts in totals.values():
        combined.update(counts)
    if not combined['paired']:
        raise ValueError('No paired crowd samples in the timed window. Use a --profile-symbols DLL.')
    return {'stride': 8, 'sampled_frames': len({frame for frame, _ in frames}),
            'by_kind': totals, 'total': dict(combined), 'depth_rejected_fraction': combined['depth'] / combined['paired'],
            'query_readiness_by_draw_delay': readiness}


def present_timing(lines, phases, *, foreground):
    """Measure renderer Presents inside the same span as the add-on markers."""
    start_ns, done_ns = phases['start'], phases['done']
    selected = []
    for line in lines:
        if not line.startswith('FRAME interval '):
            continue
        fields = dict(token.split('=', 1) for token in line.split() if '=' in token)
        if 'lastQpc' not in fields or fields.get('complete') == '0':
            continue
        hz = int(fields['qpcHz'])
        anchor_ns_hz = int(fields['lastQpc']) * 1_000_000_000
        if anchor_ns_hz < start_ns * hz:
            continue
        selected.append(fields)
        if anchor_ns_hz >= done_ns * hz:
            break
    else:
        return None

    enabled = selected[0]['enabled'] == '1'
    evidence = live.frame_timing.summarize(selected, background=not foreground, enabled=enabled)
    hz, windows = evidence['qpc_hz'], evidence['windows']
    qpc = windows[0]['last_qpc'] - sum(windows[0]['qpc_deltas'])
    if qpc * 1_000_000_000 > start_ns * hz:
        raise ValueError('Present timing does not cover the start of the benchmark')
    samples, left, right = [], [], []
    turn_ns = phases.get('right')
    previous = windows[0]['first_present'] - 1
    for window in windows:
        if window['first_present'] != previous + 1:
            raise ValueError('Present timing has a missing window')
        for frame, delta in enumerate(window['qpc_deltas'], window['first_present']):
            begin, end = qpc * 1_000_000_000, (qpc + delta) * 1_000_000_000
            if begin >= start_ns * hz and end <= done_ns * hz:
                ms = delta * 1000.0 / hz
                samples.append((frame, ms))
                if turn_ns is not None:
                    if end <= turn_ns * hz:
                        left.append(ms)
                    elif begin >= turn_ns * hz:
                        right.append(ms)
            qpc += delta
        previous = window['last_present']
    durations = [ms for _, ms in samples]
    elapsed = sum(durations)
    if not samples or (done_ns - start_ns) / 1_000_000 - elapsed > 200:
        raise ValueError('Complete Present intervals do not cover the benchmark window')
    report = dict(stats(durations, elapsed), scope=evidence['scope'], effects_enabled=enabled,
                  first_present=samples[0][0], last_present=samples[-1][0])
    if turn_ns is not None:
        if not left or not right:
            raise ValueError('Present timing is missing a camera sweep')
        report['sweeps'] = {'left': stats(left, sum(left)), 'right': stats(right, sum(right))}
    return report, samples


def renderer_output_profile(text, hdr):
    """Select output in the staged copy without resetting paper white, peak or unrelated settings."""
    section = re.compile(r'(?ims)^\[Renderer\][ \t]*(?:\r?\n|\Z)(.*?)(?=^\[|\Z)')
    if len(section.findall(text)) != 1:
        raise ValueError('The renderer profile needs one [Renderer] section')
    def select(match):
        other = re.sub(r'(?im)^[ \t]*(?:HDRPipelineVersion|SettingsOverlay|ExperimentalHDR)[ \t]*=[^\r\n]*(?:\r?\n|$)',
                       '', match[1])
        return f'[Renderer]\nHDRPipelineVersion=2\nSettingsOverlay=0\nExperimentalHDR={int(hdr)}\n' + other
    return section.sub(select, text)


def stage(args, scene, client, report):
    game, launch_flag, _ = CASES[args.case]
    haze_strength = getattr(args, 'horizon_haze', None)
    stock = args.case.startswith('stock-') or args.case in ('x64-d3d11', 'x64-vklayer')
    proxy = args.case in PROXY_CASES
    dxvk = args.case.endswith('-dxvk')
    stress = scene == stress_route.SCENE
    native = args.case.startswith('native-')
    runtime = args.runtime
    moon_art = Path('world-cache/celestial/moon.fct')
    base_game = game if not native else 'Wow.exe'
    scene_id, _ = SCENES[scene]
    spawn_map = getattr(args, 'spawn_map', None)
    world = ('Azeroth' if getattr(args, 'westfall_npcs', None)
             else spawn_map[2] if spawn_map is not None
             else fixture.map_for(scene_id)[2])
    tiles = live.RATCHET_TILES if scene in ('ratchet', 'underwater', 'harbour') else None
    if scene == 'magma':
        tiles = {f'{x}_{y}' for x in range(30,37) for y in range(43,50)}
    anchors = {fixture.VALGARDE: fixture.VALGARDE_TILE, fixture.AURORA: fixture.AURORA_TILE,
               fixture.SEWERS: fixture.SEWERS_TILE, fixture.CANOPY: fixture.CANOPY_TILE, fixture.FELWOOD: fixture.FELWOOD_TILE,
               fixture.UNDERCITY: fixture.UNDERCITY_TILE, fixture.STORMWIND: fixture.STORMWIND_TILE, fixture.THRONE: fixture.THRONE_TILE,
               fixture.GOLDSHIRE_INN: fixture.GOLDSHIRE_INN_TILE,
               fixture.GRIZZLY_TRANSMISSION: fixture.GRIZZLY_TRANSMISSION_TILE}
    anchor = anchors.get(scene_id)
    custom_spawn = getattr(args, 'spawn', None)
    if custom_spawn is not None:
        x, y = stress_route.tile(custom_spawn)
        anchor = None
        tiles = {f'{tx}_{ty}' for tx in range(x - 3, x + 4) for ty in range(y - 3, y + 4)}
    elif anchor:
        # Three neighboring tiles in each direction cover the preset's far clip.
        x, y = map(int, anchor.split('_'))
        tiles = {f'{tx}_{ty}' for tx in range(x - 3, x + 4) for ty in range(y - 3, y + 4)}
    files = {}
    uses_cache = not stock or args.case in ('x64-d3d11', 'x64-vklayer')
    cache_maps = stress_route.cache_tiles() if stress else {world if uses_cache else None: tiles}
    transmission = getattr(args, 'point_transmission_cache', None)
    staged = dict.fromkeys(relative for cache_world, cache_tiles in cache_maps.items()
                           for relative in live.copies(args.client, cache_world, base_game, cache_tiles,
                                                       data=args.data, point_transmission=not transmission and
                                                       (args.case == 'x64-d3d11' or proxy)))
    for relative in staged:
        if (args.case in ('stock-vulkan', 'x64-vklayer') and relative.name in ('WardenWorker32.exe', 'Wow.exe')
                and not (args.client / relative).is_file()):
            continue
        cache_input = uses_cache and relative.parts[0] == 'world-cache'
        if stock and not cache_input and relative.parts[0] != 'Data' and relative.name not in (
                game, 'Wow.exe', 'WardenWorker32.exe', 'Battle.net.dll', 'DivxDecoder.dll',
                'XvidDecoder.dll', 'msvcr80.dll', 'Microsoft.VC80.CRT.manifest'):
            continue
        if native and relative.name == base_game:
            continue
        files[relative] = args.data / relative.relative_to('Data') if relative.parts[0] == 'Data' else args.client / relative
    sidecar = Path('world-cache/lights/point-transmission')
    if transmission and (args.case == 'x64-d3d11' or proxy):
        for relative in live.cached_geometry_files(transmission, transmission, world, tiles):
            files[sidecar / relative] = transmission / relative
    if scene_id == fixture.GRIZZLY_TRANSMISSION and args.case == 'x64-d3d11' and custom_spawn is None:
        tile = sidecar / world / (fixture.GRIZZLY_TRANSMISSION_TILE + '.fg3')
        lamp = sidecar / 'models/050ef154e51154dde26926cbe572e8efc09ec2c631acceff9aa1a8ceffba3050.fgs'
        if tile not in files or lamp not in files:
            raise ValueError('The Grizzly lamp fixture requires its Northrend point-transmission tile and trapper lamp model')
        report['point_transmission_inputs'] = {path.as_posix(): live.digest(files[path]) for path in (tile, lamp)}
    if stress:
        for stop in stress_route.STOPS:
            map_name = fixture.map_for(stop.scene)[2]
            x, y = stress_route.tile(fixture.spawn_for(stop.scene))
            if Path(f'world-cache/{map_name}/{x}_{y}.fg3') not in files:
                raise ValueError(f'Missing the geometry cache tile for stress checkpoint {stop.name}: {map_name}/{x}_{y}')
    if not stock:
        if anchor and Path(f'world-cache/{world}/{anchor}.fg3') not in files:
            raise ValueError(f'Missing the {scene} static geometry tile')
        if not any(path.parts[:2] == ('world-cache', world) and path.suffix == '.fg3' for path in files):
            raise ValueError(f'The benchmark needs the installed {world} static geometry cache')
        for name in (*RUNTIME_FILES, game if native else 'd3d9.dll'):
            path = runtime / name
            if path.is_file() or name in ('northlight-assets.bin', 'd3d9.dll', game):
                files[Path(name)] = path
        if native and (runtime / 'XvidDecoder.dll').is_file():
            files[Path('XvidDecoder.dll')] = runtime / 'XvidDecoder.dll'
        if args.case in ('x64-native', 'x64-dxvk') and (runtime / 'water-core.dll').is_file():
            archive = Path('northlight-liquids-d3d11.bin')
            for base in (runtime, args.client):
                if (base / archive).is_file():
                    files[archive] = base / archive
                    break
        for preset in sorted((runtime / 'appearance-presets').glob('*.ini')):
            if preset.is_file():
                files[preset.relative_to(runtime)] = preset
    if args.case == 'x64-d3d11':
        for path in (args.client / 'world-cache/celestial').glob('*'):
            if path.suffix in ('.fcm', '.fct'):
                files[path.relative_to(args.client)] = path
        for path in (args.client / 'appearance-presets').glob('*.ini'):
            files[path.relative_to(args.client)] = path
        for name in ('celestial-profiles.ini', 'water.ini', 'forever-atmosphere.bin'):
            source = next((base / name for base in (runtime, args.client) if (base / name).is_file()), None)
            if source:
                files[Path(name)] = source
        for name in ('dxgi.dll', 'NorthlightD3D11.addon64', 'northlight-quality.ini'):
            if name != 'northlight-quality.ini' or (runtime / name).is_file():
                files[Path(name)] = runtime / name
        for name in ('northlight-renderer.ini', 'northlight-materials-d3d11.bin', 'northlight-liquids-d3d11.bin',
                     'northlight-liquid-styles-d3d11.bin', 'northlight-emission.bin', 'northlight-spell-fog-d3d11.bin'):
            if (runtime / name).is_file():
                files[Path(name)] = runtime / name
    if args.case == 'x64-vklayer':
        for relative in VKLAYER_FILES:
            files[relative] = runtime / relative
        quality = Path('northlight-quality.ini')
        if (runtime / quality).is_file():
            files[quality] = runtime / quality
        for base in (args.client, runtime):
            for preset in sorted((base / 'appearance-presets').glob('*.ini')):
                if preset.is_file():
                    files[preset.relative_to(base)] = preset
        for name in ('celestial-profiles.ini', 'forever-atmosphere.bin', 'northlight-emission.bin',
                     'northlight-liquids-d3d11.bin', 'water.ini', 'northlight/aurora-mask.blp',
                     'world-cache/celestial/sun.fct', 'world-cache/celestial/sun.fcm',
                     'world-cache/celestial/moon.fct', 'world-cache/celestial/moon.fcm'):
            path = Path(name)
            source = next((base / path for base in (runtime, args.client) if (base / path).is_file()), None)
            if source:
                files[path] = source
    if dxvk:
        files[Path('backend_d3d9.dll')] = args.backend
    elif args.case == 'stock-x86' and getattr(args, 'backend', None):
        # The legacy system adapter may be unavailable on an inactive desktop.
        # Load the same DXVK runtime as the proxy runs without loading Northlight.
        files[Path('d3d9.dll')] = args.backend
    if private_adapter := getattr(args, 'private_adapter_probe', None):
        files[Path('d3d9.dll')] = private_adapter
        report['private_adapter_probe'] = private_adapter.name
    if args.case == 'native-vulkan' and haze_strength is not None:
        # Imported atmosphere takes precedence over the standalone haze pass.
        files.pop(Path('forever-atmosphere.bin'), None)
    shared_settings = getattr(args, 'shared_settings', None)
    shared_hashes = tideglass_receipt.use_shared_files(files, shared_settings) if shared_settings else None
    if Path(game) not in files:
        raise ValueError(f'Missing {game} in the input client')
    pe_client = 'Wow.exe' if game == 'Wow.exe' else 'WowClient64.exe'
    live.stage_pe(files[Path(game)], pe_client)
    report['client_sha256'] = {'installed': live.digest(files[Path(game)])}
    report['runtime']['client_bits'] = 32 if pe_client == 'Wow.exe' else 64
    for name in ('d3d9.dll', 'backend_d3d9.dll', 'version.dll', 'northlight/northlight.vulkan.dll', 'dxgi.dll', 'NorthlightD3D11.addon64'):
        if Path(name) in files:
            live.stage_pe(files[Path(name)], pe_client)

    inputs = report['runtime_sha256'] = {}
    for relative, source in files.items():
        target = client / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        if relative != moon_art and live.shared_asset(relative):
            live.link_asset(source, target)
        else:
            shutil.copyfile(source, target)
            inputs[relative.as_posix()] = live.digest(target)

    if args.case == 'x64-vklayer' and scene == 'aurora':
        from renderer import aurora_mask_art
        mask = client / aurora_mask_art.MASK
        if not mask.exists():
            blob, error = aurora_mask_art.optional(client, getattr(args, 'locale', None))
            if blob is None:
                report['aurora_mask_unavailable'] = error
            else:
                mask.parent.mkdir(parents=True, exist_ok=True)
                mask.write_bytes(blob)
                inputs[aurora_mask_art.MASK.as_posix()] = live.digest(mask)

    if args.case in ('x64-vklayer', 'x64-d3d11') and (
            getattr(args, 'require_hdr', False) or getattr(args, 'require_sdr', False)):
        # Both integrations read renderer settings beside the executable.
        renderer = client / 'northlight-renderer.ini'
        text = renderer.read_text(encoding='utf-8-sig') if renderer.is_file() else '[Renderer]\n'
        renderer.write_text(renderer_output_profile(text, getattr(args, 'require_hdr', False)), encoding='utf-8')
        inputs[renderer.name] = live.digest(renderer)
    quality_file = Path('northlight-quality.ini')
    spell_fog = getattr(args, 'stock_spell_fog', None) if args.case == 'x64-vklayer' else None
    shared_layer = args.case == 'x64-vklayer' and (
        getattr(args, 'effects', None) is not None or haze_strength is not None or spell_fog is not None or bool(shared_settings))
    if args.case == 'x64-vklayer' and getattr(args, 'effects', None) is not None:
        # northlight.debug.ini holds diagnostics only; the effects are set through the shared northlight-quality.ini.
        profile = client / 'northlight' / 'northlight.debug.ini'
        text = re.sub(r'(?im)^[ \t]*(?:debug|hide)[ \t]*=[^\r\n]*(?:\r?\n|$)', '', profile.read_text(encoding='utf-8-sig'))
        profile.write_text(text.rstrip() + '\ndebug = 0\nhide = none\n', encoding='utf-8')
        inputs['northlight/northlight.debug.ini'] = live.digest(profile)

    if (client / 'water-core.dll').is_file():
        archive_list = client / 'northlight-water-archives.txt'
        archives = client_archives.chain(client, locale=getattr(args, 'locale', None) or 'enGB')
        archive_list.write_text(''.join(f'./{path.relative_to(client).as_posix()}\n' for path in archives), encoding='utf-8')
        inputs[archive_list.name] = live.digest(archive_list)
    if args.case == 'x64-d3d11':
        reshade = client / 'ReShade.ini'
        reshade.write_text('[OVERLAY]\nLanguage=en-US\nTutorialProgress=4\n', encoding='ascii')
        inputs[reshade.name] = live.digest(reshade)

    if not stock:
        config = '[Renderer]\nHDRPipelineVersion=2\nSettingsOverlay=0\n'
        if mode := getattr(args, 'engine_mode', None):
            config += f'EngineMode={mode}\n'
            report['engine_mode'] = mode
        hdr = (args.case.endswith('-hdr') or (dxvk and getattr(args, 'dxvk_hdr', False)) or
               (args.case in NATIVE_PROXY_CASES and getattr(args, 'require_hdr', False)))
        config += f'ExperimentalHDR={int(hdr)}\n'
        if args.case in NATIVE_PROXY_CASES:
            config += 'Backend=native\nNativeHDROn12=0\nHDRColorSpace=1\n'
        if dxvk:
            rule = 'dxvk2' if getattr(args, 'dxvk2', False) else 'dxvk'
            config += f'Backend={rule}\nBackendPath=backend_d3d9.dll\n'
            (client / 'dxvk.conf').write_text('d3d9.presentInterval = 0\ndxvk.allowFse = False\n'
                                             'd3d9.enumerateByDisplays = False\n', encoding='ascii')
            inputs['dxvk.conf'] = live.digest(client / 'dxvk.conf')
        renderer = client / 'northlight-renderer.ini'
        renderer.write_text(config, encoding='ascii')
        inputs[renderer.name] = live.digest(renderer)
    settings = {}
    if not stock or shared_layer or (args.case == 'x64-d3d11' and getattr(args, 'effects', None) is not None):
        quality = client / quality_file
        template = quality if quality.is_file() else live.fp.RENDERER / 'windows-package' / quality.name
        profile = template.read_text(encoding='utf-8-sig')
        if not shared_layer:
            settings.update(CommandStream=int(proxy or launch_flag == '-vulkan'), StreamFrameSkip=0)
        if not shared_layer or shared_settings:
            settings['RenderProfile'] = int(args.render_profile)
        if stress:
            settings.update(Preset='Quality', Effects=1, GI=1, WorldShadows=1, WorldFog=1, LocalLights=1,
                            ActorShadows=1, PointShadows=1, AutoBump=1, ContactAO=1, Weather=1,
                            FogClouds=1, Godrays=1, RainLens=1, SnowLens=1, SnowFrost=1, SandLens=1,
                            TreeCanopy=1, TreeCrown=1, EquipmentLights=1, SpellLayer=1, SpellFog=1, NameMask=1)
        if getattr(args, 'effects', None) is not None:
            settings['Effects'] = args.effects
        if shared_layer and getattr(args, 'effects', None) == 1:
            tokens = set((getattr(args, 'evidence_family', None) or '1').split(','))
            if tokens & {'Lights', 'Gi'}:
                settings.update(LAYER_LIGHTS_QUALITY)
            if 'Gi' in tokens:
                settings.update(LAYER_GI_QUALITY)
        if haze_strength is not None and (args.case == 'native-vulkan' or shared_layer):
            settings.update(WorldFog=1, HorizonHaze=haze_strength)
        if spell_fog is not None:
            settings.update(SpellFog=spell_fog, **({'SpellLayer': 1} if spell_fog else {}))
        if (not shared_layer or shared_settings) and (args.render_profile or getattr(args, 'profile_crowd_visibility', False)):
            settings.update(Diagnostics=1, DiagReplayProbe=0)
        elif getattr(args, 'present_intervals', False):
            settings.update(Diagnostics=0, DiagReplayProbe=0)
        if getattr(args, 'gi_ray_query', None):
            settings['Diagnostics'] = 1   # the "GIRAYQUERY off" line of a CPU run needs it
        if shared_layer and (getattr(args, 'spell_visual_kit', None) is not None or getattr(args, 'require_aurora', False)):
            settings['Diagnostics'] = 1   # a command capture needs the PIPELINE lines logged since startup
        for key in settings:
            profile = re.sub(rf'(?im)^[;#]?[ \t]*{key}[ \t]*=[^\r\n]*(?:\r?\n|$)', '', profile)
        profile, count = re.subn(r'(?im)^\[Quality\][ \t]*$',
                                 '[Quality]\n' + '\n'.join(f'{key}={value}' for key, value in settings.items()), profile)
        if count != 1:
            raise ValueError('The renderer quality profile needs one [Quality] section')
        quality.write_text(profile, encoding='utf-8')
        inputs[quality.name] = live.digest(quality)
    if args.case in tideglass_receipt.CASES:
        reader = tideglass_receipt.reflection_reader(args.case, client / game)
        water, distance = {}, getattr(args, 'reflection_distance', None)
        if distance:
            water_file = client / 'water.ini'
            if not water_file.is_file():
                raise ValueError('--reflection-distance needs a staged water.ini')
            water = tideglass_receipt.set_reflection_distance(water_file, distance, reader)
            inputs[water_file.name] = live.digest(water_file)
        report['settings'] = tideglass_receipt.staged_settings(
            client, args.case, reader, shared=shared_hashes, quality=settings, water=water, reflection_distance=distance)
    if getattr(args, 'explore', False):
        return
    addon = client / 'Interface' / 'AddOns' / ADDON
    addon.mkdir(parents=True)
    for filename in (f'{ADDON}.toc', f'{ADDON}.lua', 'StressRoute.lua'):
        path = addon / filename
        shutil.copyfile(FIXTURES / path.name, path)
        inputs[path.name] = live.digest(path)
    screenshot = args.case in GAME_SCREENSHOT_CASES and getattr(args, 'capture_frame', False)
    scene_config = addon / 'Scene.lua'
    scene_config.write_text(f'NorthlightStressRoute = {str(stress).lower()}\n'
                            f'NorthlightBenchmarkRotate = {str(scene in ROTATING_SCENES).lower()}\n'
                            f'NorthlightBenchmarkVulkan = {str(native and launch_flag == "-vulkan").lower()}\n'
                            f'NorthlightBenchmarkScreenshot = {str(screenshot).lower()}\n', encoding='ascii')
    if getattr(args, 'replay_seconds', 10) != 10:
        with scene_config.open('a', encoding='ascii') as config:
            config.write(f'NorthlightReplayWindowMs = {args.replay_seconds * 1000}\n')
    inputs[scene_config.name] = live.digest(scene_config)


def verify_launched_client(path, report):
    clients = report['client_sha256']
    clients['launched'] = live.digest(path)
    if clients['launched'] != clients['installed']:
        raise ValueError(f'The staged {path.name} differs from the installed executable')


def vulkan_log(output):
    return live.log_lines(output / 'vulkan.log') or live.log_lines(output / 'wow_client.log')


def vklayer_world_image(path, resolution, reflection_witness=0):
    # The layer writes the world target before bloom and UI as top-down BGRA8.
    width, height = map(int, resolution.split('x'))
    data = path.read_bytes()
    if (len(data) < 54 or data[:2] != b'BM' or
            struct.unpack_from('<IiiHHI', data, 14) != (40, width, -height, 1, 32, 0)):
        raise ValueError(f'Expected a {resolution} top-down 32-bit world snapshot')
    offset, = struct.unpack_from('<I', data, 10)
    if offset < 54 or len(data) != offset + width * height * 4:
        raise ValueError('Incomplete Vulkan layer world snapshot')
    def pixel(x, y):
        index = offset + 4 * (y * width + x)
        return data[index:index + 3][::-1]

    detail = vulkan_image_detail(width, height, pixel, 'Vulkan world snapshot')
    if reflection_witness == 1:
        detail['reflection_hit_pixels'] = sum(
            data[i] <= 2 and 174 <= data[i + 1] <= 181 and data[i + 2] <= 2
            for i in range(offset, len(data), 4))
    elif reflection_witness == 6:
        detail['static_mirror_hit_pixels'] = sum(
            174 <= data[i] <= 181 and 174 <= data[i + 1] <= 181 and data[i + 2] <= 2
            for i in range(offset, len(data), 4))
    stage = 'Tideglass reflection mask before lighting and fog' if reflection_witness else 'world before bloom and UI'
    return {'file': path.name, 'stage': stage, 'width': width, 'height': height,
            **detail, 'sha256': live.digest(path)}


def vulkan_image_detail(width, height, pixel, name):
    # Sample the same central terrain band away from the HUD for both images.
    samples = []
    for y in range(height * 4 // 10, height * 7 // 10, max(1, height // 100)):
        for x in range(width // 4, width * 3 // 4, max(1, width // 160)):
            red, green, blue = pixel(x, y)
            samples.append(round(.2126 * red + .7152 * green + .0722 * blue))
    samples.sort()
    low, high = samples[len(samples) // 10], samples[9 * len(samples) // 10]
    nonblack = sum(value > 5 for value in samples) / len(samples)
    if high - low < 5 or nonblack < .25:
        raise ValueError(f'The {name} has insufficient visible detail (luma {low}..{high})')
    return {'terrain_luma_p10': low, 'terrain_luma_p90': high, 'terrain_nonblack': round(nonblack, 4)}


def move_menu_screenshot(screenshots_dir, menu_dir, output, resolution, after_ns):
    """Move a fresh menu-phase TGA out of Screenshots/ so the in-world game_screenshot check still sees one TGA."""
    paths = sorted(p for p in screenshots_dir.glob('WoWScrnShot_*.tga') if p.stat().st_mtime_ns >= after_ns)
    if len(paths) != 1:
        raise ValueError(f'Expected one fresh menu-phase screenshot, found {len(paths)}')
    menu_dir.mkdir(parents=True, exist_ok=True)
    moved = menu_dir / paths[0].name
    paths[0].replace(moved)
    return game_screenshot(menu_dir, output, resolution, after_ns)


def crowd_shadow_contrast(path):
    """Fixed 4K daytime Dalaran fixture only. Two nearby patches on the pavement."""
    from PIL import Image, ImageStat

    with Image.open(path) as shot:
        if shot.size != (3840, 2160):
            raise ValueError('The Dalaran player shadow check needs a 3840x2160 screenshot')

        def red(box):
            return ImageStat.Stat(shot.crop(box).convert('RGB')).mean[0]

        feet = red((1828, 1800, 2008, 1904))
        reference = red((1560, 1800, 1700, 1904))
    # In the standard stationary 512 fixture the measured ratios are
    # 0.60 with the shadow and 1.15 with all player sections rejected.
    ratio = feet / reference if reference else None
    return dict(player_red=feet, reference_red=reference, ratio=ratio,
                visible=reference >= 32 and 0.25 <= ratio <= 0.82)


def game_screenshot(directory, output, resolution, done_ns):
    from PIL import Image

    paths = list(directory.glob('WoWScrnShot_*.tga'))
    if len(paths) != 1 or paths[0].stat().st_mtime_ns < done_ns:
        raise ValueError('Expected one fresh in-game screenshot after gameplay timing')
    path = paths[0]
    # The game closes its TGA after writing this footer, including on the RLE path.
    with path.open('rb') as stream:
        if path.stat().st_size < 26:
            raise ValueError('Incomplete in-game screenshot')
        stream.seek(-18, os.SEEK_END)
        if stream.read() != b'TRUEVISION-XFILE.\0':
            raise ValueError('Incomplete in-game screenshot')
    with Image.open(path, formats=('TGA',)) as image:
        width, height = image.size
        if (width, height) != tuple(map(int, resolution.split('x'))):
            raise ValueError(f'Expected a {resolution} in-game screenshot, received {width}x{height}')
        rgb = image.convert('RGB')
        pixels = rgb.load()
        rgb.save(output)
        detail = vulkan_image_detail(width, height, lambda x, y: pixels[x, y], 'in-game screenshot')
    return {'file': output.name, 'stage': 'in-game SDR screenshot with HUD', 'width': width, 'height': height,
            **detail, 'sha256': live.digest(output)}


def vulkan_effect_profile(lines, ticks):
    frames = []
    current = None
    for line in lines:
        if header := re.fullmatch(r'VULKAN_PROFILE effectsFrame=(\d+) totalCpuMs=([\d.]+) totalGpuMs=(-?[\d.]+) '
                                  r'cpuGpuAdditive=0 observedQpc=(\d+) qpcHz=(\d+)', line):
            serial, cpu, gpu, qpc, hz = header.groups()
            tick = int(qpc) * 1_000_000_000
            current = None
            if int(hz) and ticks['start'] * int(hz) <= tick <= ticks['done'] * int(hz):
                current = {'serial': serial, 'total': (float(cpu), float(gpu)), 'passes': {}}
                frames.append(current)
        elif current and (stage := re.fullmatch(r'VULKAN_EFFECT effectsFrame=(\d+) pass=([a-z-]+) '
                                                r'cpuMs=([\d.]+) gpuMs=(-?[\d.]+) intervals=\d+', line)):
            if stage[1] == current['serial']:
                current['passes'][stage[2]] = (float(stage[3]), float(stage[4]))
    gpu_samples = sum(frame['total'][1] >= 0 for frame in frames)
    if not frames or not gpu_samples:
        raise ValueError('Expected Vulkan effect profiles with GPU timestamps during the timing window')

    def summarize(values):
        cpu = [pair[0] for pair in values]
        gpu = [pair[1] for pair in values if pair[1] >= 0]
        return {'mean_cpu_ms': mean(cpu), 'max_cpu_ms': max(cpu),
                'mean_gpu_ms': mean(gpu), 'max_gpu_ms': max(gpu)}

    passes = {}
    for name in sorted({name for frame in frames for name in frame['passes']}):
        values = [frame['passes'].get(name, (0, 0 if frame['total'][1] >= 0 else -1)) for frame in frames]
        passes[name] = dict(summarize(values), active_samples=sum(name in frame['passes'] for frame in frames))
    return {'scope': 'Retired effect samples observed during the timing window', 'samples': len(frames),
            'gpu_samples': gpu_samples, 'total': summarize([frame['total'] for frame in frames]), 'passes': passes}


def vklayer_pass_gpu(lines, start_ns, done_ns):
    """Mean GPU ms per injected pass from the layer's periodic `EFFECTS gpu ms per pass` lines logged inside the
    timing window; start_ns and done_ns are wall-clock (time.time_ns) endpoints, the log carries local time of day."""
    day_ms = 86_400_000

    def time_of_day(ns):
        moment = datetime.fromtimestamp(ns / 1e9)
        return round(((moment.hour * 60 + moment.minute) * 60 + moment.second) * 1000 + moment.microsecond / 1000)

    start, span = time_of_day(start_ns), time_of_day(done_ns) - time_of_day(start_ns)
    totals, passes_seen, samples = {}, 0, 0
    for line in lines:
        head = re.match(r'(\d+):(\d+):(\d+)\.(\d+) \[\s*\d+\] EFFECTS gpu ms per pass \(periodic, (\d+) world passes\): (.*)$', line)
        if not head:
            continue
        hour, minute, second, milli, passes, items = head.groups()
        if (((int(hour) * 60 + int(minute)) * 60 + int(second)) * 1000 + int(milli) - start) % day_ms > span % day_ms:
            continue
        samples += 1
        passes_seen += int(passes)
        for name, ms in re.findall(r'(?:^|, )(.+?) (-?\d+(?:\.\d+)?)(?=, |$)', items):
            totals.setdefault(name, []).append((float(ms), int(passes)))
    if not samples:
        raise ValueError('Expected periodic EFFECTS gpu ms per pass lines in the layer log during the timing window')
    return {'scope': 'Mean GPU ms per pass per periodic layer log line inside the timing window, weighted by world passes',
            'samples': samples, 'world_passes': passes_seen,
            'passes': {name: sum(ms * n for ms, n in values) / sum(n for _, n in values) for name, values in sorted(totals.items())}}


def d3d11_percentiles(values):
    samples = sorted(values)
    return {'p50_ms': median(samples), 'p95_ms': samples[math.ceil(.95 * len(samples)) - 1]}


def d3d11_color_chain(lines, ticks, frames):
    gpu = []
    copies = Counter()
    for line in lines:
        match = re.search(r'Northlight D3D11 color chain gpuMs=(\d+\.\d+) copies=(\d+) qpc=(\d+) qpcHz=(\d+)$', line)
        if not match:
            continue
        ms, count, qpc, hz = match.groups()
        tick, frequency = int(qpc) * 1_000_000_000, int(hz)
        if frequency and ticks['start'] * frequency <= tick <= ticks['done'] * frequency:
            gpu.append(float(ms))
            copies[int(count)] += 1
    if not gpu:
        raise ValueError('Expected D3D11 color-chain GPU timestamps during the timing window')
    return {'samples': len(gpu), 'gpu': d3d11_percentiles(gpu), 'frame': d3d11_percentiles(frames),
            'intermediate_copies': dict(sorted(copies.items()))}


def d3d11_fog_profile(lines, ticks, *, require_tiles=False):
    rows = []
    for line in lines:
        match = re.search(r'Northlight D3D11 fog GPU marchMs=(\d+\.\d+) lampMs=(-?\d+\.\d+) mode=(\w+) sources=(\d+)'
                          r'(?: tiled=(\d+))? qpc=(\d+) qpcHz=(\d+)$', line)
        if not match:
            continue
        march, lamp, mode, sources, tiled, qpc, hz = match.groups()
        tick, frequency = int(qpc) * 1_000_000_000, int(hz)
        if frequency and ticks['start'] * frequency <= tick <= ticks['done'] * frequency:
            rows.append(dict(tick_ns=tick // frequency, march_ms=float(march), lamps_ms=float(lamp),
                             mode=mode, sources=int(sources), tiled_sources=int(tiled or 0)))
    if not rows:
        raise ValueError('Expected D3D11 fog GPU timestamps during the timing window')
    if require_tiles and not any(row['tiled_sources'] for row in rows):
        raise ValueError('The tiled actor fog march never ran during the timing window')

    def summarize(key):
        samples = [row[key] for row in rows if row[key] >= 0]
        if not samples:
            return {'samples': 0}
        return {'samples': len(samples), **d3d11_percentiles(samples)}

    return {'march': summarize('march_ms'), 'local_scattering': summarize('lamps_ms'), 'samples': rows}


# The liquid each water fixture has to show, and the line the x64 proxy logs once it was drawn.
LIQUID_SCENES = {'ratchet': 'surface', 'harbour': 'surface', 'underwater': 'underwater', 'sewers': 'underwater', 'magma': 'magma',
                 'undercity': 'slime'}
D3D9_LIQUID_LINES = {'surface': 'TIDEGLASS x64 water surface shaded ', 'underwater': 'TIDEGLASS x64 underwater view drawn ',
                     'magma': 'TIDEGLASS x64 magma surface captured ', 'slime': 'TIDEGLASS x64 slime surface captured '}


def d3d9_water_evidence(output, lines, scene):
    if scene not in LIQUID_SCENES:
        return {}
    for adapter in ('TIDEGLASS x64 layout preflight ', 'TIDEGLASS cooperative integration active.'):
        if not any(line.startswith(adapter) for line in lines):
            raise ValueError(f'The x64 water adapter did not start in {live.LOG} (missing "{adapter.strip()}")')
    core = next((line for line in live.log_lines(output / 'water-core.log') if 'cooperative core started' in line), None)
    if not core:
        raise ValueError('water-core.dll did not start (no start line in water-core.log)')
    witness = next((line for line in lines if line.startswith(D3D9_LIQUID_LINES[LIQUID_SCENES[scene]])), None)
    if not witness:
        raise ValueError(f'Northlight x64 did not draw the liquid of {scene} with Tideglass')
    return {'water_core': core, 'tideglass_witness': witness}


def fp16_game_scene(lines):
    # A reset invalidates all preceding format observations.
    latest = next((i for i in reversed(range(len(lines))) if lines[i].startswith('HDR native scene storage=')), None)
    if latest is None or 'storage=encoded-fp16 ' not in lines[latest]:
        return False
    return any('HDR boundary ' in line and 'sceneFormat=113' in line for line in lines[latest:])


def backend_evidence(args, output, scene=None):
    lines = live.log_lines(output / live.LOG)
    if mode := getattr(args, 'engine_mode', None):
        if f'ENGINE mode={mode} restart-required=1' not in lines:
            raise ValueError(f'The x86 proxy did not confirm EngineMode={mode}')
        installed = [line for line in lines if line.startswith('ENGINE math ')]
        if mode == 'accelerated':
            if installed != ['ENGINE math constants=active']:
                raise ValueError('The optimized engine math did not initialize')
        elif installed or (mode == 'off' and any(line.startswith((
                'NATIVE_M2 ', 'M2 workers status=', 'BLP mip guard status=', 'GLUE lighting selection status=')) for line in lines)):
            raise ValueError('Unexpected engine modifications for the selected mode')
    if args.case in ('stock-d3d11', 'x64-d3d11'):
        device = next((line for line in live.log_lines(output / 'd3d11.log') if line.startswith('device created:')), None)
        if not device or lines:
            raise ValueError('Expected a fresh D3D11 device log')
        passes = live.log_lines(output / 'ReShade.log')
        frame = next((line for line in reversed(passes)
                      if (match := re.search(r'Northlight D3D11 world frame (\d+),', line))
                      and int(match.group(1)) >= 60), '')
        active = bool(frame)
        disabled = args.case == 'x64-d3d11' and getattr(args, 'effects', None) == 0
        if disabled and not any('Northlight D3D11 Effects=0' in line for line in passes):
            raise ValueError('The D3D11 add-on did not confirm Effects=0')
        if disabled and any('Northlight D3D11 world frame ' in line for line in passes):
            raise ValueError('The D3D11 add-on rendered a world pass with Effects=0')
        if active != (args.case == 'x64-d3d11' and not disabled):
            raise ValueError('D3D11 world-pass activity did not match the requested backend')
        if active and f'MSAA x{args.msaa},' not in frame:
            raise ValueError(f'The world target did not use the requested MSAA x{args.msaa}')
        samples = [int(match[1]) for line in passes if (match := re.search(r'first visible samples=(\d+)', line))]
        reflected = [int(match[1]) for line in passes
                     if (match := re.search(r'Tideglass scenery reflection samples=(\d+)', line))]
        water_fog_mode = next((match[1] or 'authored-froxels' for line in passes if (match := re.search(
            r'Tideglass surface resolved (?:authored )?fog at liquid depth(?: source=([a-z-]+))?', line))), '')
        submerged_reflections = max((int(match[1]) for line in passes if (match := re.search(
            r'Tideglass submerged scenery reflection samples=(\d+)', line))), default=0)
        submerged_air = max((float(match[1]) for line in passes if (match := re.search(
            r'Tideglass submerged observed air weight=(\d+\.\d+)', line))), default=0.0)
        magma_samples = max((int(match[1]) for line in passes
                             if (match := re.search(r'Tideglass lava surface, first visible samples=(\d+)', line))),
                            default=0)
        slime_transition = max((int(match[1]) for line in passes if (match := re.search(
            r'Tideglass regional slime transition, first visible samples=(\d+)', line))), default=0)
        authored_receivers = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 authored receiver protection samples=(\d+)', line))), default=0)
        receiver_normals = {'native': 0, 'material': 0}
        for line in passes:
            if match := re.search(r'Northlight D3D11 (native|material) receiver normals samples=(\d+)', line):
                receiver_normals[match[1]] = max(receiver_normals[match[1]], int(match[2]))
        material_specular = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 material specular samples=(\d+)', line))), default=0)
        material_height = next((
            dict(zip(('polarity','details','balance','filter'),map(int,match.groups())))
            for line in passes if (match := re.search(
                r'Northlight D3D11 material height polarity=(\d+) details=(\d+) balance=(\d+) filter=(\d+)', line))), {})
        dual_actor_draws = next(((int(match[1]), int(match[2])) for line in passes if (match := re.search(
            r'Northlight D3D11 dual moving actor surfaces sun=(\d+) moon=(\d+)', line))), (0, 0))
        dual_actor_fine = any(re.search(r'Northlight D3D11 dual moving actor surfaces .* fine=1/1\b', line)
                              for line in passes)
        grass_directional = grass_point = 0
        for line in passes:
            if grass := re.search(r'Northlight D3D11 detail doodad shadow caster directionalDraws=(\d+) pointDraws=(\d+)', line):
                grass_directional = max(grass_directional, int(grass[1]))
                grass_point = max(grass_point, int(grass[2]))
        point_transmission_casters = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 point transmission caster draws=(\d+) readyCubes=[1-9]\d*', line))), default=0)
        shadow_steps = [
            {'surfaces': int(match[1]), 'fog_sources': int(match[2]),
             'froxels': bool(int(match[3])), 'previous_weight': float(match[4])}
            for line in passes if (match := re.search(
                r'Northlight D3D11 directional shadow step surfaces=(\d+) fogSources=(\d+) froxels=(\d) previousWeight=([\d.]+)', line))
            and 0 < float(match[4]) < 1]
        dual_fog_actor_draws = next(((int(match[1]), int(match[2])) for line in passes if (match := re.search(
            r'Northlight D3D11 dual moving actor fog sun=(\d+) moon=(\d+)', line))), (0, 0))
        quest_marker_samples = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 quest-marker samples restored=(\d+)', line))), default=0)
        name_samples, name_debug_samples = (
            max((int(match[1]) for line in passes if (match := re.search(
                rf'Northlight D3D11 protected world names visibleSamples=(\d+) debug={mode}\b', line))), default=0)
            for mode in (0, 1))
        menu_probe_geometry = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 native backdrop probe GI triangles=(\d+)', line))), default=0)
        menu_shadow_casters = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 native backdrop shadows casters=(\d+)', line))), default=0)
        menu_point_pixels = max((int(match[1]) for line in passes if (match := re.search(
            r'Northlight D3D11 native backdrop point shadow pixels=(\d+)', line))), default=0)
        fog_history_measurements = [
            {'qpc_ns': int(match[1]), 'changed_pixels': int(match[2])}
            for line in passes if (match := re.search(r'Northlight D3D11 moving fog history qpc_ns=(\d+) changed_pixels=(\d+)', line))]
        backdrop = any('Northlight D3D11 native backdrop weather lens' in line for line in passes)
        if getattr(args, 'menu_weather', False) and not backdrop:
            raise ValueError('The dwarf character-menu backdrop did not render its snow lens')
        adapter = next((match[1] for line in passes
                        if (match := re.search(r'Running on (.+?) Driver [\d.]+\.$', line))), '')
        return {'renderer_active': active, 'device': device, 'adapter': adapter, 'world_pass': frame,
                'regional_appearance': bool(re.search(r'\bgrade=1\b', frame)),
                'water_samples': max(samples, default=0), 'tideglass_surface': any(samples),
                'water_reflection_samples': max(reflected, default=0),
                'water_surface_fog': bool(water_fog_mode),
                'water_surface_fog_mode': water_fog_mode,
                'filtered_water_waves': any('Northlight D3D11 Tideglass filtered water waves' in line for line in passes),
                'terrain_puddles': any('Northlight D3D11 Tideglass terrain puddles' in line for line in passes),
                'water_rain_rings': any('Northlight D3D11 Tideglass surface rain rings' in line for line in passes),
                'native_rain_splashes': any('Northlight D3D11 received native rain splash packet' in line for line in passes),
                'world_rain_streaks': next((line for line in passes if 'Northlight D3D11 native rain streaks' in line),''),
                'world_rain_mist': next((line for line in passes if 'Northlight D3D11 native rain mist suppressed' in line),''),
                'world_rain_capture': next((line for line in passes if 'Northlight D3D11 captured native rain packets=' in line),''),
                'world_snow': next((line for line in passes if 'Northlight D3D11 native world snow vertices=' in line),''),
                'world_snow_capture': next((line for line in passes if 'Northlight D3D11 captured native snow packets=' in line),''),
                'weather_lens': any('Northlight D3D11 weather lens' in line for line in passes),
                'world_sand': any('Northlight D3D11 weather lens sand' in line for line in passes),
                'underwater': any('Northlight D3D11 Tideglass underwater' in line for line in passes),
                'underwater_wmo_cache': any('Northlight D3D11 Tideglass submerged WMO cache' in line for line in passes),
                'underwater_foam': any('Northlight D3D11 Tideglass shared underwater foam' in line for line in passes),
                'underwater_scenery_reflections': submerged_reflections,
                'underwater_observed_air': submerged_air,
                'magma': magma_samples > 0, 'magma_samples': magma_samples,
                'regional_slime_transition_samples': slime_transition,
                'sky_dome': any('Northlight D3D11 native sky dome palette' in line for line in passes),
                'cloud_shadows': any('Northlight D3D11 cloud layer coverage=' in line for line in passes),
                'sky_clouds': any('Northlight D3D11 cloud layer coverage=' in line and 'artwork=1' in line for line in passes),
                'fog_banks': any('Northlight D3D11 regional fog banks' in line for line in passes),
                'authored_volumetric_fog': any('Northlight D3D11 authored volumetric fog' in line for line in passes),
                'authored_world_bloom': any('Northlight D3D11 authored fog owns SDR world bloom' in line for line in passes),
                'dual_celestial_fog': any('Northlight D3D11 simultaneous solar and lunar fog contributions' in line for line in passes),
                'dual_celestial_fog_actors': all(dual_fog_actor_draws),
                'dual_celestial_fog_sun_actor_draws': dual_fog_actor_draws[0],
                'dual_celestial_fog_moon_actor_draws': dual_fog_actor_draws[1],
                'fog_history': any('Northlight D3D11 reprojected fog history' in line for line in passes),
                'fog_history_measurements': fog_history_measurements,
                'fog_froxels': any('Northlight D3D11 authored fog froxel atlas resolved' in line for line in passes),
                'fog_froxel_reuse': any('Northlight D3D11 authored fog froxel atlas reused' in line for line in passes),
                'fog_froxel_reprojection': any('Northlight D3D11 authored fog froxel coefficients reprojected' in line for line in passes),
                'dual_celestial_surface': any('Northlight D3D11 simultaneous solar and lunar surface shadows' in line for line in passes),
                'dual_celestial_actors': all(dual_actor_draws),
                'dual_celestial_actor_detail': dual_actor_fine,
                'dual_celestial_sun_actor_draws': dual_actor_draws[0],
                'dual_celestial_moon_actor_draws': dual_actor_draws[1],
                'grass_shadows': grass_directional,
                'grass_point_shadows': grass_point,
                'point_transmission_casters': point_transmission_casters,
                'shadow_step_samples': shadow_steps,
                'directional_shadow_steps': any(step['surfaces'] for step in shadow_steps),
                'directional_fog_shadow_steps': any(step['fog_sources'] and not step['froxels'] for step in shadow_steps),
                'directional_froxel_shadow_steps': any(step['fog_sources'] and step['froxels'] for step in shadow_steps),
                'moon_floor': max((int(match[1]) for line in passes if (match := re.search(
                    r'Northlight D3D11 regional MoonFloor shadowed march cells=(\d+)', line))), default=0),
                'local_lamp_fog': any('Northlight D3D11 local lamp volumetric scattering' in line for line in passes),
                'authored_receiver_samples': authored_receivers,
                'native_receiver_normal_samples': receiver_normals['native'],
                'material_receiver_normal_samples': receiver_normals['material'],
                'material_specular_samples': material_specular,
                'material_height_controls': material_height,
                'quest_marker_samples': quest_marker_samples,
                'protected_world_names': name_samples or name_debug_samples,
                'world_name_debug': name_debug_samples,
                'quest_marker_gray_body': any('Northlight D3D11 native quest marker gray body' in line for line in passes),
                'quest_marker_gray_glow': any('Northlight D3D11 native quest marker gray glow' in line for line in passes),
                'linear_hdr_hud': any('Northlight D3D11 linear HDR HUD blend' in line for line in passes),
                'encoded_hdr_hud': any('Northlight D3D11 encoded HDR HUD blend' in line for line in passes),
                'native_local_lights': any('Northlight D3D11 native local-light ownership active' in line for line in passes),
                'celestial_glare': any('Northlight D3D11 native-anchored late glare' in line for line in passes),
                'solar_surface': any('Northlight D3D11 solar surface' in line for line in passes),
                'lunar_surface': any('Northlight D3D11 lunar surface' in line for line in passes),
                'aurora_emission': any('Northlight D3D11 native aurora emission' in line for line in passes),
                'aurora_probe_lighting': any('Northlight D3D11 native aurora probe illumination' in line for line in passes),
                'sky_lightning': any('Northlight D3D11 native sky lightning emission' in line for line in passes),
                'lightning_world_lighting': any('Northlight D3D11 native lightning world illumination' in line for line in passes),
                'hdr_world_emission': any('Northlight D3D11 HDR world emission' in line for line in passes),
                'hdr_squared_alpha': any('Northlight D3D11 HDR native squared-alpha emission' in line for line in passes),
                'tree_canopy': any('Northlight D3D11 native tree canopy lighting active' in line for line in passes),
                'spell_fog': any('Northlight D3D11 native SpellFog draw' in line for line in passes),
                'spell_fog_banks': any('Northlight D3D11 SpellFog ground bank contribution' in line for line in passes),
                'spell_fog_early': any('Northlight D3D11 SpellFog early transparent phase' in line for line in passes),
                'moving_particle_lights': any('Northlight D3D11 native moving particle lights' in line for line in passes),
                'menu_contact': any('Northlight D3D11 native backdrop contact composite' in line for line in passes),
                'menu_precipitation': any('Northlight D3D11 native backdrop precipitation' in line for line in passes),
                'supplemental_haze': next((line for line in passes if 'Northlight D3D11 supplemental haze map=' in line), ''),
                'menu_gi': menu_probe_geometry,
                'menu_shadows': menu_shadow_casters,
                'menu_atmosphere': any('Northlight D3D11 native backdrop authored atmosphere' in line for line in passes),
                'menu_sky': any('Northlight D3D11 native backdrop authored sky' in line for line in passes),
                'menu_point_shadow': menu_point_pixels,
                'terrain_shadow_suppressed': any('Northlight D3D11 native terrain shadow suppressed' in line for line in passes),
                'blob_shadow_attenuated': any('Northlight D3D11 native round ground shadow control mode=attenuated' in line for line in passes),
                'blob_shadow_disabled': any('Northlight D3D11 native round ground shadow control mode=disabled' in line for line in passes),
                'menu_weather': backdrop,
                'hdr_scene_fp16': any('FP16 HDR world processed' in line for line in passes),
                'hdr_output': next((line for line in reversed(passes) if 'FP16 scRGB presentation active' in line or
                                    'HDR requested, output is SDR' in line), '')}
    active = any(line.startswith('D3D9 device wrapped.') for line in lines)
    hdr = any(line.startswith('HDR experimental requested=1 active=1 ') for line in lines)
    effects = getattr(args, 'effects', None)
    water = {}
    if effects is not None and args.case != 'x64-vklayer':
        _, settings, _, master = gameplay_runtime.d3d9_quality(lines)
        observed = settings.get('Effects')
        if args.case not in NORTHLIGHT_D3D9_CASES or not (active and master and observed == effects):
            raise ValueError(f'Expected a healthy wrapped Northlight D3D9 device with Effects={effects} '
                             f'in {live.LOG} (observed Effects={observed})')
        # A successful wrap and an Effects=1 setting can precede a permanent
        # failure on the first depth snapshot, before the world even loads.
        if effects and args.case in ('x64-native', 'x64-dxvk'):
            failure = next((line for line in lines if line.startswith(('DISABLED:', 'WORLD DISABLED:'))), None)
            if failure:
                raise ValueError(f'Northlight x64 failed with Effects=1 in {live.LOG} ({failure})')
            water = d3d9_water_evidence(output, lines, scene)
    if getattr(args, 'render_profile', False) and args.case in NORTHLIGHT_D3D9_CASES:
        profile = next((line for line in reversed(lines) if line.startswith('PROFILE effective ')), '')
        if not (active and profile.startswith('PROFILE effective diagnostics=1 renderProfile=1 replayProbe=0 ')):
            raise ValueError('Expected active Northlight RenderProfile with diagnostics enabled')
    if args.case.endswith('-dxvk'):
        v2 = getattr(args, 'dxvk2', False)
        rule = 'dxvk2' if v2 else 'dxvk'
        backend = [line for line in lines if line.startswith('BACKEND selected=') and f' rules={rule} ' in line
                   and line.endswith(' fallback=0') and (not v2 or ' runtime=v2.' in line)]
        stream = any(line.startswith('CSTREAM active ') and ' frameSkip=0 ' in line for line in lines)
        expect_hdr = getattr(args, 'dxvk_hdr', False)
        if not (backend and stream and active) or hdr != expect_hdr:
            mode = 'HDR' if expect_hdr else 'SDR'
            raise ValueError(f'Expected active DXVK {mode} effects and CommandStream with frame skipping off')
        log = next((output / name for name in LOGS[-2:] if (output / name).is_file()), output / LOGS[-2])
        evidence = {'renderer_active': active, 'adapter': live.dxvk_adapter(log, args.dxvk_adapter), 'backend': backend[-1], **water}
        if expect_hdr:
            # A device reset can replace the initial HDR surface with an SDR one.
            _, marker, swapchain = '\n'.join(live.log_lines(log)).rpartition('Presenter: Actual swapchain properties:')
            surface = (r'(?m)^info:\s+Format:\s+VK_FORMAT_R16G16B16A16_SFLOAT[ \t]*\n'
                       r'info:\s+Color space:\s+VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT[ \t]*$')
            if not marker or not re.search(surface, swapchain):
                raise ValueError('Expected the final DXVK swapchain to use FP16 scRGB')
            evidence['hdr_output'] = 'FP16 scRGB'
            evidence['hdr_scene_fp16'] = fp16_game_scene(lines)
            if getattr(args, 'require_hdr', False) and not evidence['hdr_scene_fp16']:
                raise ValueError('Expected an FP16 game scene in addition to the DXVK scRGB swapchain')
        return evidence
    if CASES[args.case][1] == '-vulkan':
        haze_strength = getattr(args, 'horizon_haze', None)
        vk_lines = vulkan_log(output)
        swapchain = next((line for line in reversed(vk_lines) if 'swapchain created' in line), '')
        hdr = args.case == 'native-vulkan-hdr'
        surface_format = ('R16G16B16A16_SFLOAT / EXTENDED_SRGB_LINEAR' if hdr else 'B8G8R8A8_UNORM / SRGB_NONLINEAR')
        if (surface_format + ', IMMEDIATE' not in swapchain or
                not any('first frame presented' in line for line in vk_lines)):
            raise ValueError(f'Expected the native Vulkan {"HDR scRGB" if hdr else "SDR"} swapchain and a completed Present')
        result = {'swapchain': swapchain, 'adapter': next((line for line in vk_lines if 'chose adapter' in line), None)}
        if args.case == 'stock-vulkan':
            if lines:
                raise ValueError('The stock Vulkan case produced a Northlight renderer log')
            if (output / 'northlight.vulkan.log').exists():
                raise ValueError('The stock Vulkan case loaded the Northlight Vulkan layer')
        elif args.case == 'x64-vklayer':
            layer = live.log_lines(output / 'northlight.vulkan.log')
            if lines or not any('LAYER VK_LAYER_NORTHLIGHT loaded into ' in line and
                                'wowclient64.exe ' in line.lower() for line in layer):
                raise ValueError('Expected the Northlight player layer in the stock Vulkan client')
            manifest = next((match for line in layer if (match := re.search(
                r'MANIFEST (.+) records=(\d+) spirvFilesHashed=(\d+)', line))), None)
            if (not manifest or Path(manifest[1]) != args.vulkan_shaders or
                    not 0 < int(manifest[3]) <= int(manifest[2])):
                raise ValueError('The layer did not identify shaders from the selected client manifest')
            wsi = next((match for line in reversed(layer) if (match := re.search(
                r'WSI first present swapchain=([\da-f]+) frame=(\d+) format=(\d+) colorSpace=(\d+) scrgb=([01]) result=(-?\d+)(?: hdr10=[01])?$', line))), None)
            advertised = next((match for line in reversed(layer) if (match := re.search(
                r'WSI surface formats count=(\d+) appColorSpaceExt=([01]) scrgbAdvertised=([01])(?: hdr10Advertised=[01])?$', line))), None)
            if wsi:
                result['layer_wsi_present'] = dict(swapchain=wsi[1], frame=int(wsi[2]), format=int(wsi[3]),
                                                   color_space=int(wsi[4]), scrgb=bool(int(wsi[5])), result=int(wsi[6]))
            if getattr(args, 'private_adapter_probe', None) and (not wsi or int(wsi[6]) != 0):
                raise ValueError('The stock renderer did not present on its native Vulkan swapchain')
            if wsi and wsi[5] == '1' and int(wsi[6]) == 0:
                result['hdr_output'] = 'FP16 scRGB'
            if getattr(args, 'require_sdr', False) and (not wsi or wsi[5] != '0' or int(wsi[6]) != 0):
                raise ValueError('Expected a Vulkan layer SDR present')
            world = next((line for line in reversed(layer) if 'HDR stock world ' in line), '')
            result['hdr_scene_fp16'] = 'storage=fp16' in world
            if getattr(args, 'require_hdr', False) and not (result.get('hdr_output') and result['hdr_scene_fp16']):
                raise ValueError('Expected a Vulkan layer FP16 world and a completed scRGB present')
            if advertised:
                result['layer_wsi_formats'] = dict(count=int(advertised[1]), app_color_space_extension=bool(int(advertised[2])),
                                                   scrgb_advertised=bool(int(advertised[3])))
            disabled = next((line for line in layer if re.search(r'(?:^|\] )VULKAN world effects disabled$', line)), None)
            contact = any('CONTACTAO first injection after world pass' in line for line in layer)
            ao_variant = next((match for line in reversed(layer) if (match := re.search(
                r'\] AO active method=(\d+) quality=(\d+)', line))), None)
            haze = any('HORIZONHAZE active' in line for line in layer)
            local_lights_active = any('LOCALLIGHTS active ' in line for line in layer)
            local_lights = max((int(match[1]) for line in layer
                                if (match := re.search(r'LOCALLIGHTS active map=.+ count=(\d+) batches=', line))), default=0)
            world_composite = any('WORLDCOMPOSITE active ' in line for line in layer)
            catalogue_fog = next((match[1] for line in layer if (match := re.search(
                r'CATALOGUEFOG active map=\S+ medium=(imported|regional)$', line))), None)
            point_shadow_active = any('POINTSHADOW refresh ' in line for line in layer)
            point_shadow_slots = max((int(match[1]) for line in layer if (match := re.search(
                r'POINTSHADOW refresh map=\S+ slots=(\d+) faces=\d+ limit=\d+$', line))), default=0)
            probe_gi = max((int(match[1]) for line in layer
                            if (match := re.search(r'LOCALPROBEGI active map=.+ valid=([1-9]\d*) complete=[01] coarse=[01] threads=\d+$', line))), default=0)
            probe_gi_lamps = max((int(match[1]) for line in layer if (match := re.search(
                r'LOCALPROBEGI catalogue bounce map=\S+ points=([1-9]\d*)$', line))), default=0)
            sun_shadow = any('STATICSUN active' in line for line in layer)
            native_owned = any('STATICSUN native owned=1' in line for line in layer)
            actor_shadow = any('ACTORSHADOW' in line for line in layer)
            far_sun_shadow = any('STATICSUN far active' in line for line in layer)
            actor_sun_draws = max((int(match[1]) for line in layer if (match := re.search(
                r'STATICSUN actors active map=\S+ direct draws=([1-9]\d*)$', line))), default=0)
            actor_sun_batches = max((int(match[1]) for line in layer if (match := re.search(
                r'STATICSUN actor indirect replay batches=([1-9]\d*)$', line))), default=0)
            fog_sun_shadow = any('WORLDFOG static sun shadows active' in line for line in layer)
            fog_depth_filter = any('WORLDFOG depth filter active' in line for line in layer)
            solar_glare = any('SOLARGLARE recorded' in line for line in layer)
            lunar_glare = any('LUNARGLARE recorded' in line for line in layer)
            haze_edge = any('HORIZONHAZE edge active' in line for line in layer)
            haze_solar = any('HORIZONHAZE solar active' in line for line in layer)
            rain_fog = any('RAINFOG active' in line for line in layer)
            fog_clouds = any('FOGCLOUDS active' in line for line in layer)
            sky_clouds = any('SKYCLOUDS active' in line for line in layer)
            actor_ao = next((match for line in layer if (match := re.search(
                r'AOACTOR active method=(\d+) draws=(\d+)', line))), None)
            actor_indirect = next((match for line in layer if (match := re.search(
                r'AOACTOR indirect replay batches=(\d+)', line))), None)
            tideglass_draws = tideglass_receipt.layer_draws(layer)
            underwater = next((match for line in layer if (match := re.search(
                r'TIDEGLASS underwater active medium=(water|slime) depth=([\d.]+)(?: source=(client|archive))?', line))), None)
            surface = any('TIDEGLASS surface active material=water prefix=verified' in line for line in layer)
            reflections = any('TIDEGLASS reflections active mode=screen-space' in line for line in layer)
            mirror = any('TIDEGLASS static mirror active source=world-cache' in line for line in layer)
            mirror_cache = next((match for line in layer if (match := re.search(
                r'TIDEGLASS static mirror ready map=(\S+) nodes=(\d+) bytes=(\d+) radius=([\d.]+)', line))), None)
            rings = any(re.search(r'TIDEGLASS rain rings active model=(analytic|native)\b', line) for line in layer)
            native_impacts = any('TIDEGLASS native rain impacts drawn count=' in line for line in layer)
            ship_wakes = max((int(match[1]) for line in layer if (match := re.search(
                r'TIDEGLASS ship wakes active map=\S+ boats=([1-9]\d*)$', line))), default=0)
            actor_mirror = max((int(match[1]) + int(match[2] or 0) for line in layer if (match := re.search(
                r'TIDEGLASS actor reflection submitted flat-plane static-cache direct=(\d+)(?: indirect=(\d+))? height=-?[\d.]+ faces=\d+$', line))), default=0)
            magma_receiver = max((int(match[1]) for line in layer if (match := re.search(
                r'TIDEGLASS magma receiver active material=magma draws=([1-9]\d*) prefix=verified$', line))), default=0)
            magma_surface = any('TIDEGLASS magma shade active' in line for line in layer)
            aurora = next((match for line in layer if (match := re.search(
                r'AURORA active admitted=([1-9]\d*) executed=(\d+) ribbon=([\da-f]+) mask=([\da-f]+)', line))), None)
            bloom = any('CONTACTBLOOM active' in line for line in layer)
            # HDR owns bloom when the world uses the linear presentation path.
            hdr_bloom = bool(result.get('hdr_output') and result['hdr_scene_fp16'] and
                             any('HDR world bloom active' in line for line in layer))
            world_fog = any('WORLDFOG active' in line for line in layer)
            regional_fog = any('REGIONALFOG active' in line for line in layer)
            night_brightness = any('NIGHTBRIGHTNESS active' in line for line in layer)
            fog_terrain = next((match for line in layer if (match := re.search(
                r'WORLDFOG terrain active map=(\S+) ground=(-?[\d.]+) origin=\((-?\d+) (-?\d+)\) cells=(\d+)', line))), None)
            fog_noise = next((match for line in layer if (match := re.search(
                r'WORLDFOG noise active map=(\S+) weight=([\d.]+) seconds=([\d.]+)', line))), None)
            rain = any('RAINLENS active' in line for line in layer)
            snow = any('SNOWLENS active' in line for line in layer)
            frost = any('FROST active' in line for line in layer)
            sand = any('SANDLENS active' in line for line in layer)
            rain_blend = any('RAINBLEND ' in line for line in layer)
            menu_backdrop = any('MENUBACKDROP proven' in line for line in layer)
            menu_weather_active = any('MENUWEATHER active' in line for line in layer)
            sky_dome = any('SKYDOME ' in line for line in layer)
            sky_layers = any('SKYLAYERS ' in line for line in layer)
            sky_flash = any('SKYFLASH active' in line for line in layer)
            aurora_gi = any('AURORAGI snapshot active' in line for line in layer)
            regional_appearance = any('REGIONALAPPEARANCE active' in line for line in layer)
            if effects is not None:
                settings = [line for line in layer if re.search(r'CONTACTAO settings:', line)]
                # Effects=0 zeroes every mapped value; Effects=1 leaves them to the D3D9 defaults, so only the switches are pinned.
                # A family runs when the evidence list holds its token or the accepted list holds its name.
                gate, accepted = next(((m.group(1).split(','), m.group(2) or '') for line in layer
                                       if (m := re.search(r'GATE evidence=(\S+)(?: accepted=(.*))?$', line))), (['1'], ''))
                family_on = lambda token, name: token in gate or gate == ['1'] or name in accepted
                if getattr(args, 'evidence_family', None) == 'none' and gate != ['none']:
                    raise ValueError(f'The layer opened evidence families {",".join(gate)} in a run without evidence')
                regional = effects if effects == 0 or family_on('Fog', 'Fog and atmosphere') else 0
                expected = {'debug=0', f'bloom={effects}', f'worldfog={effects}', f'regionalfog={regional}', 'hide=none'}
                if effects == 0:
                    expected |= {'strength=0.000', 'haze=0', 'nightbrightness=0', 'rainlens=0', 'snowlens=0', 'snowfrost=0', 'sandlens=0'}
                if not settings or not all(expected.issubset(line.split()) for line in settings):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} settings')
                outdoor = [line for line in layer if re.search(r'OUTDOOR settings:', line)]
                if not outdoor or (effects == 0 and not all('fogclouds=0' in line.split() for line in outdoor)):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} fog banks setting')
                sky = [line for line in layer if re.search(r'SKYCLOUDS settings:', line)]
                if not sky or (effects == 0 and not all('skyclouds=0' in line.split() for line in sky)):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} sky clouds setting')
                water = [line for line in layer if re.search(r'TIDEGLASS settings:', line)]
                if not water or (effects == 0 and not all('tideglassunderwater=0' in line.split() for line in water)):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} underwater setting')
                if effects == 0 and (not disabled or any((contact, haze, bloom, world_fog, regional_fog, fog_terrain,
                                                          fog_noise, fog_clouds, sky_clouds, haze_edge, haze_solar, rain_fog,
                                                          actor_ao, underwater, surface, reflections, mirror, rings, aurora,
                                                          night_brightness, local_lights_active, catalogue_fog, point_shadow_active, world_composite,
                                                          probe_gi, probe_gi_lamps, actor_mirror, magma_receiver, magma_surface,
                                                          rain, snow, frost, sand,
                                                          sun_shadow, far_sun_shadow, actor_sun_draws, actor_sun_batches,
                                                          native_owned, actor_shadow,
                                                          fog_sun_shadow, fog_depth_filter,
                                                          solar_glare, lunar_glare, ship_wakes, tideglass_draws,
                                                          sky_dome, sky_layers, sky_flash, aurora_gi,
                                                          regional_appearance))):
                    raise ValueError('Expected the Vulkan layer to confirm Effects=0 with no injected world effects')
                if effects == 1 and (disabled or not (contact and (bloom or hdr_bloom))):
                    raise ValueError('Expected an active Vulkan layer world pass with Effects=1')
                if effects == 1 and scene in SHADOW_EVIDENCE_SCENES and family_on('Shadows', 'Directional shadows'):
                    # The client's own shadow quality is staged to 0 (stage_native_shadow_quality), so the layer owns the producer.
                    if not native_owned:
                        raise ValueError('Expected STATICSUN native owned=1: the client shadow quality was not read as 0')
                    if not (sun_shadow or world_composite):   # the composite replaces STATICSUN active
                        raise ValueError('Expected STATICSUN active or WORLDCOMPOSITE active with the Shadows family on')
                    if scene == 'crowd8' and not actor_shadow:
                        raise ValueError('Expected ACTORSHADOW lines on crowd8 with the Shadows family on')
                if effects == 1 and scene in LIQUID_SCENES and family_on('Tideglass', 'Tideglass'):
                    drawn = {'surface': surface, 'underwater': underwater, 'magma': magma_surface,
                             'slime': any('TIDEGLASS slime active ' in line for line in tideglass_draws)}
                    if not drawn[LIQUID_SCENES[scene]]:
                        raise ValueError(f'The layer did not draw the liquid of {scene} with the Tideglass family on')
                if effects == 0 or not family_on('Tideglass', 'Tideglass'):
                    if leaked := tideglass_draws or tideglass_receipt.layer_switches_on(layer):
                        raise ValueError(f'The layer ran Tideglass with the family off ({leaked[0]})')
                if effects == 1 and family_on('ScreenWeather', 'Screen weather'):
                    if getattr(args, 'menu_weather', False) and not (menu_backdrop and menu_weather_active):
                        raise ValueError('Expected MENUBACKDROP proven and MENUWEATHER active with --menu-weather')
                    if getattr(args, 'menu_backdrop', None) and not menu_backdrop:
                        raise ValueError('Expected MENUBACKDROP proven with --menu-backdrop')
                    if (getattr(args, 'rain', False) or getattr(args, 'weather', None) == 'rain') and not rain_blend:
                        raise ValueError('Expected RAINBLEND with rain weather on x64-vklayer')
            world = disabled or next((line for line in layer if 'EFFECTHOST frame over colour view ' in line and 'ok=1' in line), None)
            if not world or any('a pass could not be recorded' in line for line in layer):
                raise ValueError('The Vulkan layer did not record a successful world pass')
            if getattr(args, 'capture_frame', True) and not any(
                    f'SHOT wrote {args.resolution} world target' in line for line in layer):
                raise ValueError('Missing completed Vulkan world snapshot in the layer log')
            if haze_strength is not None:
                profiles = [line.split() for line in layer if re.search(r'CONTACTAO settings:', line)]
                if not profiles or any(f'haze={haze_strength}' not in profile for profile in profiles):
                    raise ValueError(f'The Vulkan layer did not confirm staged Horizon Haze strength {haze_strength}')
                if haze != bool(haze_strength):
                    raise ValueError(f'The Vulkan layer did not render the requested Horizon Haze state ({haze_strength})')
            water_snapshot = sorted({match[1] for line in layer if (match := re.search(
                r'WATERSCENE captured prefix=(secondary-boundary|mixed-secondary)', line))})
            if getattr(args, 'water_snapshot', False) and not water_snapshot:
                raise ValueError('The layer did not record a pre-water color and depth snapshot')
            if water_snapshot:
                result['pre_water_snapshots'] = water_snapshot
            if getattr(args, 'require_water_surface', False) and not surface:
                raise ValueError('The layer did not record the Tideglass surface composite')
            if surface:
                result['tideglass_surface'] = True
            if reflections:
                result['tideglass_reflections'] = True
            if mirror and mirror_cache:
                result['tideglass_static_mirror'] = dict(map=mirror_cache[1], nodes=int(mirror_cache[2]),
                                                         bytes=int(mirror_cache[3]), radius=float(mirror_cache[4]))
            if rings:
                result['tideglass_rain_rings'] = True
            if native_impacts:
                result['native_rain_splashes'] = True
            if ship_wakes:
                result['tideglass_ship_wakes'] = ship_wakes
            if actor_mirror:
                result['tideglass_actor_mirror_draws'] = actor_mirror
            if magma_receiver:
                result['tideglass_magma_receiver_draws'] = magma_receiver
            if magma_surface:
                result['tideglass_magma_surface'] = True
            if any('STOCKM2FOGLIGHT active map=' in line for line in layer):
                result['equipment_fog'] = True
            if any('SPELLFOG stock additive pipeline matched' in line for line in layer):
                result['spell_fog_additive_pipeline'] = True
            if any('SPELLFOG stock additive draw leased frame=' in line for line in layer):
                result['spell_fog_additive_draw'] = True
            if any('SPELLFOG medium published frame=' in line or 'SPELLFOG additive medium published frame=' in line
                   for line in layer):
                result['spell_fog_medium'] = True
                if result.get('spell_fog_additive_draw'):
                    result['spell_fog_additive_medium'] = True
            if getattr(args, 'require_aurora', False) and not aurora:
                raise ValueError('The layer did not authenticate and render the stock Aurora draw')
            if aurora:
                result['aurora'] = dict(admitted=int(aurora[1]), executed=int(aurora[2]), ribbon=aurora[3], mask=aurora[4])
            result.update(layer_loaded=True, tideglass_draws=tideglass_draws, world_pass=world, shaders_hashed=int(manifest[3]),
                          contact_ao=contact, horizon_haze=haze, haze_edge=haze_edge, haze_solar=haze_solar,
                          bloom=bloom or hdr_bloom, hdr_bloom=hdr_bloom, world_fog=world_fog, rain_fog=rain_fog, fog_clouds=fog_clouds, sky_clouds=sky_clouds,
                          regional_fog=regional_fog, night_brightness=night_brightness, rain_lens=rain,
                          snow_lens=snow, snow_frost=frost, sand_lens=sand, local_lights=local_lights,
                          catalogue_fog=catalogue_fog, point_shadow_slots=point_shadow_slots, world_composite=world_composite,
                          local_probe_gi=probe_gi, local_probe_gi_lamps=probe_gi_lamps,
                          static_sun_shadows=sun_shadow, volume_sun_shadows=fog_sun_shadow,
                          far_sun_shadows=far_sun_shadow, directional_actor_draws=actor_sun_draws,
                          directional_actor_indirect_batches=actor_sun_batches, fog_depth_filter=fog_depth_filter,
                          solar_glare=solar_glare, lunar_glare=lunar_glare)
            result['fog_terrain'] = dict(map=fog_terrain[1], ground=float(fog_terrain[2]),
                                         origin=[int(fog_terrain[3]), int(fog_terrain[4])], cells=int(fog_terrain[5])) if fog_terrain else None
            result['fog_noise'] = dict(map=fog_noise[1], weight=float(fog_noise[2]), seconds=float(fog_noise[3]),
                                        resident=any('WORLDFOG noise volume resident' in line for line in layer)) if fog_noise else None
            result['ao_variant'] = dict(method=int(ao_variant[1]), quality=int(ao_variant[2])) if ao_variant else None
            result['actor_ao'] = dict(method=int(actor_ao[1]), draws=int(actor_ao[2])) if actor_ao else None
            if actor_indirect:
                result['actor_indirect_batches'] = int(actor_indirect[1])
            if underwater:
                result['tideglass_underwater'] = dict(medium=underwater[1], depth=float(underwater[2]))
                if underwater[3]:
                    result['tideglass_underwater']['source'] = underwater[3]
        else:
            submission = next((line for line in reversed(vk_lines) if 'separate submission=' in line), '')
            if 'separate submission=1 skip delayed presents=0' not in submission:
                raise ValueError('Expected native Vulkan CommandStream with frame skipping off')
            result['submission'] = submission
            if haze_strength is not None:
                statuses = [match[1] for line in live.log_lines(output / 'server.log')
                            if (match := re.fullmatch(r'BENCH_EFFECTS (?!witness:)[^:]+:[^:]+:([^:]+)', line))]
                expected = 'active' if haze_strength else 'disabled'
                observed = statuses[-1] if statuses else 'unavailable'
                if observed != expected:
                    raise ValueError(f'Native Vulkan Horizon Haze reported {observed}; expected {expected}')
                result['horizon_haze'] = bool(haze_strength)
        return result
    if args.case in NATIVE_PROXY_CASES:
        if getattr(args, 'desktop', None) == 'private' and 'OFFSCREEN private client hidden HAL host ready=1' not in lines:
            raise ValueError('Private native D3D9 requires the matching --offscreen or profiling build with a hidden HAL host')
        backend = next((line for line in lines if line.startswith('BACKEND selected=') and
                        ' runtime=non-DXVK rules=native ' in line and line.endswith(' fallback=0')), None)
        present = next((line for line in lines if line.startswith('HDR native DXGI Present ') and
                        'HDR10' in line and 'D3D9 CPU readback' in line), None)
        stream = any(line.startswith('CSTREAM active ') and ' frameSkip=0 ' in line for line in lines)
        require_hdr = getattr(args, 'require_hdr', False)
        occluded = next((line for line in lines if line.startswith('HDR native DXGI Occluded ') and
                         'HDR10' in line and 'D3D9 CPU readback' in line), None)
        private_transfer = getattr(args, 'desktop', None) == 'private' and occluded
        if (not (active and backend and stream) or hdr != (args.case.endswith('-hdr') or require_hdr)
                or (hdr and not (present or private_transfer))):
            raise ValueError('Expected the classic system D3D9 renderer with every-frame submission')
        evidence = {'renderer_active': active, 'backend': backend, 'hdr_present': present, **water}
        if hdr:
            evidence.update(hdr_output='HDR10', hdr_scene_fp16=fp16_game_scene(lines), hdr_occluded=occluded)
            if require_hdr and not evidence['hdr_scene_fp16']:
                raise ValueError('Expected an FP16 game scene in addition to the native HDR10 swapchain')
        return evidence
    if args.case.startswith('native-'):
        if 'NORTHLIGHT native client: D3D9 factory attached' not in lines:
            raise ValueError('The source-linked client did not attach its D3D9 factory')
        present = next((line for line in lines if line.startswith('HDR native DXGI Present ') and
                        'transfer=D3D9On12 GPU' in line), None)
        occluded = next((line for line in lines if line.startswith('HDR native DXGI Occluded ') and
                         'transfer=D3D9On12 GPU' in line), None)
        private_transfer = getattr(args, 'desktop', None) == 'private' and occluded
        passthrough = next((line for line in lines if line.startswith('X64 D3D9 passthrough:')), None)
        if args.case.endswith('-hdr') and not (active and hdr and (present or private_transfer)):
            raise ValueError('Expected active native D3D9On12 scRGB presentation')
        if not args.case.endswith('-hdr') and (hdr or not (active or passthrough)):
            raise ValueError('Expected an SDR Northlight device or a logged capability fallback')
        caps = next((line for line in lines if line.startswith('Backend capabilities:')), None)
        return {'renderer_active': active, 'adapter': caps, 'hdr_present': present,
                'hdr_occluded': occluded, 'passthrough': passthrough}
    lines = live.log_lines(output / 'gx.log')
    if not any('CGxDeviceD3d::DeviceSetFormat()' in line for line in lines):
        raise ValueError('This client did not start its stock D3D9 engine')
    return {'renderer_active': False, 'adapter': next((line for line in lines if 'DeviceAdapterID()' in line), None)}


def stop_server(server):
    if server.poll() is None:
        server.terminate()
        server.wait(timeout=5)


def primary_display_pixels():
    class DisplayMode(ctypes.Structure):
        # DEVMODEW layout, including the portions unused by this query.
        _fields_ = [('device_name', wintypes.WCHAR * 32), ('versions', wintypes.WORD * 2),
                    ('size', wintypes.WORD), ('driver_extra', wintypes.WORD), ('fields', wintypes.DWORD),
                    ('position', wintypes.POINT), ('orientation', wintypes.DWORD), ('fixed_output', wintypes.DWORD),
                    ('printer_options', wintypes.SHORT * 5), ('form_name', wintypes.WCHAR * 32),
                    ('log_pixels', wintypes.WORD), ('bits_per_pixel', wintypes.DWORD),
                    ('width', wintypes.DWORD), ('height', wintypes.DWORD), ('other_fields', wintypes.DWORD * 10)]

    mode = DisplayMode(size=ctypes.sizeof(DisplayMode))
    # EnumDisplaySettingsW reports physical pixels regardless of DPI awareness.
    current_settings = wintypes.DWORD(0xFFFFFFFF)  # ENUM_CURRENT_SETTINGS; DWORD is 64-bit c_ulong off Windows
    if not ctypes.windll.user32.EnumDisplaySettingsW(None, current_settings, ctypes.byref(mode)):
        raise ValueError('Cannot determine the primary display resolution')
    return mode.width, mode.height


def park_window(user, hwnd):
    # Character selection is complete. Keep the owned window visible in the
    # background without letting it activate again during a sweep.
    window = wintypes.HWND(hwnd)
    user.EnableWindow(window, False)
    if user.GetForegroundWindow() == hwnd:
        user.ShowWindowAsync(window, 0)  # SW_HIDE
        user.ShowWindowAsync(window, 4)  # SW_SHOWNOACTIVATE
    user.SetWindowPos(window, wintypes.HWND(1), 0, 0, 0, 0, 0x4013)  # HWND_BOTTOM, async, no activation or resize


def check_window(report, observations, size, *, foreground):
    report['focus_samples'] = len(observations)
    report['foreground_samples'] = sum(focused for focused, _ in observations)
    report['observed_sizes'] = sorted({extent for _, extent in observations if extent is not None})
    missing = sum(extent is None for _, extent in observations)
    expected_focus = len(observations) if foreground else 0
    problems = []
    if len(observations) < 20:
        problems.append(f'only {len(observations)} window samples, expected at least 20')
    if missing:
        problems.append(f'game window missing in {missing}/{len(observations)} samples')
    if report['foreground_samples'] != expected_focus:
        problems.append(f'expected stable {report["focus_mode"]} focus, '
                        f'foreground in {report["foreground_samples"]}/{len(observations)} samples')
    if report['observed_sizes'] != [size] and report['observed_sizes']:
        observed = ', '.join(f'{width}x{height}' for width, height in report['observed_sizes'])
        problems.append(f'expected client size {size[0]}x{size[1]}, observed {observed}')
    if problems:
        raise ValueError('Timing window rejected (' + ' | '.join(problems) + ')')


def startup_display_failure(pid):
    """Recognize the client's fatal display dialog on the fixture desktop."""
    user = ctypes.windll.user32
    get_text = user.SendMessageTimeoutW
    get_text.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM,
                         wintypes.UINT, wintypes.UINT, ctypes.POINTER(ctypes.c_size_t))
    get_text.restype = wintypes.LPARAM
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    message = 'Failed to find a suitable display device.'
    found = None

    @callback_type
    def read_control(hwnd, _):
        nonlocal found
        buffer = ctypes.create_unicode_buffer(512)
        result = ctypes.c_size_t()
        # WM_GETTEXT on the dialog's controls, bounded by SMTO_ABORTIFHUNG.
        if get_text(hwnd, 0x000D, len(buffer), ctypes.addressof(buffer), 0x0002, 200,
                    ctypes.byref(result)) and buffer.value.strip().startswith(message):
            found = buffer.value.strip()
            return False
        return True

    user.EnumChildWindows.argtypes = (wintypes.HWND, callback_type, wintypes.LPARAM)
    for dialog in live.process_windows(pid, '#32770'):
        user.EnumChildWindows(dialog, read_control, 0)
        if found:
            return found
    return None


def d3d11_mesh_travel(process, scene, signal, server_log, renderer_log, timeout, *, spawn=None):
    marker = re.compile(
        r'Northlight D3D11 probe geometry id=(\d+) map=(\w+) center=([\d.,-]+) '
        r'triangles=(\d+) reused=(\d+) retained=(\d+) atlas=(\d+) priority=(\d+) '
        r'build_ms=([\d.]+) bvh_ms=([\d.]+)')
    spawn = fixture.spawn_for(scene) if spawn is None else spawn
    stops = []
    deadline = time.monotonic() + timeout
    for sequence in (0, 2, 3):
        destination = fixture.mesh_travel_stop(spawn, sequence) if sequence else spawn
        previous = stops[-1]['build_id'] if stops else 0
        if sequence:
            signal.touch(exist_ok=False)
        acknowledgement = f'CAMERA_ROUTE_ACK sequence={sequence}'
        while process.poll() is None and time.monotonic() < deadline:
            if not sequence or acknowledgement in live.log_lines(server_log):
                for line in reversed(live.log_lines(renderer_log)):
                    if not (match := marker.search(line)):
                        continue
                    build, map_name, center, triangles, reused, retained, atlas, priority, build_ms, bvh_ms = match.groups()
                    center = tuple(map(float, center.split(',')))
                    if (int(build) <= previous or (stops and map_name != stops[0]['map'])
                            or math.dist(center, destination[:3]) > 32):
                        continue
                    if int(triangles) <= 0 or int(atlas) <= 0 or priority != '1' or int(retained) > 32 * 1024 * 1024:
                        raise ValueError(f'The D3D11 probe publication at stop {sequence} did not use the bounded fast cache')
                    stops.append({'sequence': sequence, 'build_id': int(build), 'map': map_name,
                                  'center': center, 'destination': destination[:3], 'triangles': int(triangles),
                                  'reused_triangles': int(reused), 'retained_cache_bytes': int(retained),
                                  'atlas_size': int(atlas), 'geometry_ms': float(build_ms), 'bvh_ms': float(bvh_ms)})
                    break
                if stops and stops[-1]['sequence'] == sequence:
                    break
            time.sleep(.1)
        else:
            raise ValueError(f'The D3D11 mesh travel did not publish new geometry and probes at stop {sequence}')
    if not any(stop['reused_triangles'] for stop in stops[1:]):
        raise ValueError('The D3D11 mesh travel did not reuse geometry on either warm leg')
    return stops


def validation_report(args, output, report):
    """Fold the validation log into the report. A run counts only if the log proves the layer loaded."""
    if not args.validation:
        return
    log = output / VALIDATION_LOG
    found = vk_validation.summary(log.read_text(encoding='utf-8', errors='replace') if log.is_file() else '')
    report['vulkan_validation'].update(found)
    if not found['loaded']:
        raise ValueError(f'{VALIDATION_LOG} does not show the Khronos validation layer loaded')


def layer_snapshot(client, process):
    # The readback waits for the GPU. Request it after timing has completed.
    layer_dir = client / 'northlight'
    (layer_dir / 'shot.request').touch()
    deadline = time.monotonic() + 10
    while process.poll() is None and time.monotonic() < deadline:
        if (layer_dir / 'shot.bmp').is_file() and any('SHOT wrote ' in line for line in
                live.log_lines(layer_dir / 'northlight.vulkan.log')):
            break
        time.sleep(.1)
    else:
        raise ValueError('The Vulkan layer did not complete a fresh in-world snapshot within 10s')


def present_log(root, case):
    return live.log_lines(root / (PRESENT_TRACE if case in PRESENT_TRACE_CASES else live.LOG))


def collect_stress(args, output, report, lines, markers, *, partial=False):
    result, intervals = stress_route.report(lines, markers, foreground=args.desktop == 'foreground',
                                             max_frame=args.stress_max_frame_ms,
                                             require_recovery=args.stress_require_recovery, partial=partial,
                                             common_witnesses=args.case in PRESENT_TRACE_CASES,
                                             check_water=args.case in ('x86-dxvk', 'x86-native')
                                             and not getattr(args, 'dxvk_hdr', False))
    result['complete'] = not partial
    report.update(stress_route=result, timing=result['timing'], timing_scope='CPU Present intervals')
    with (output / 'present-frame-times.csv').open('x', encoding='ascii', newline='') as file:
        rows = csv.writer(file)
        rows.writerow(('present_qpc_ns', 'previous_qpc_ns', 'device', 'present'))
        rows.writerows(intervals)
    if result['failures'] and not partial:
        raise ValueError('; '.join(result['failures']))


def server_mode(args):
    return ['--photo-mode', '--photo-crowd'] if getattr(args, 'explore', False) else ['--gameplay-benchmark']


def load_walk_route(path):
    """Read and check a walk route. Event and checkpoint times count from the end of the warmup."""
    data = path.read_bytes()
    route = json.loads(data)
    fields = ('scene', 'map', 'spawn', 'warmup_seconds', 'events', 'checkpoints')
    if not isinstance(route, dict) or set(route) != set(fields):
        raise ValueError('expected exactly the fields ' + ', '.join(fields))
    world = SCENES.get(route['scene'], (None,))[0] if isinstance(route['scene'], str) else None
    if world is None or route['scene'] == stress_route.SCENE or world in FLYING_WORLDS:
        raise ValueError('the scene must be a walking scene')
    fixture.parse_spawn_map(route['map'])
    route['spawn'] = fixture.parse_spawn(route['spawn'])

    def seconds(value):
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
            raise ValueError(f'{value!r} is not a time in seconds')
        return value

    seconds(route['warmup_seconds'])
    held, last = set(), 0
    for event in route['events']:
        if not isinstance(event, dict) or set(event) != {'seconds', 'key', 'action'}:
            raise ValueError('each event needs seconds, key and action')
        if seconds(event['seconds']) < last:
            raise ValueError('the events must be in time order')
        last, key = event['seconds'], event['key']
        if key not in WALK_KEYS or event['action'] not in ('down', 'up') or (event['action'] == 'up') != (key in held):
            raise ValueError(f"unexpected {key} {event['action']} at {last:g} seconds")
        held ^= {key}
    if held or not last:
        raise ValueError('the events must press and release every key')
    marks = [seconds(mark) for mark in route['checkpoints']]
    if not marks or marks != sorted(set(marks)) or marks[0] == 0 or marks[-1] >= last:
        raise ValueError('the checkpoints must be in time order and inside the walk')
    return {**route, 'file': path.name, 'sha256': live.digest(path)}


def post_walk_key(hwnd, name, action):
    user = ctypes.windll.user32
    key = WALK_KEYS[name]
    down = action == 'down'
    state = (1 if down else 0xc0000001) | user.MapVirtualKeyW(key, 0) << 16
    if not user.PostMessageW(hwnd, 0x0100 if down else 0x0101, key, state):   # WM_KEYDOWN, WM_KEYUP
        raise ValueError('The game window did not accept a key')


def foreground_window():
    user = ctypes.windll.user32
    user.GetForegroundWindow.restype = wintypes.HWND
    return user.GetForegroundWindow()


def walk_clock():
    """One moment on the clocks of the layer log (local time) and the server log."""
    now = datetime.now()
    return {'log_time': now.strftime('%H:%M:%S.') + f'{now.microsecond // 1000:03d}', 'tick_ns': fixture.benchmark_clock_ns()}


def walk_client(process, server, hwnd, route, walk):
    """Play the route's keys into the client window. `walk` keeps what happened, also when the walk stops early."""
    walk.update(status='INTERRUPTED', events=[])
    held = set()

    def wait_until(tick_ns):
        while True:
            if process.poll() is not None:
                raise ValueError('the client closed')
            if server.poll() is not None:
                raise ValueError('the loopback fixture stopped')
            if not hwnd or foreground_window() != hwnd:
                raise ValueError('the game window lost focus')
            remaining = tick_ns - fixture.benchmark_clock_ns()
            if remaining <= 0:
                return
            time.sleep(min(remaining / 1e9, .02))

    try:
        wait_until(fixture.benchmark_clock_ns() + int(route['warmup_seconds'] * 1e9))
        walk['start'] = walk_clock()
        start = walk['start']['tick_ns']
        for event in route['events']:
            wait_until(start + int(event['seconds'] * 1e9))
            post_walk_key(hwnd, event['key'], event['action'])
            (held.add if event['action'] == 'down' else held.discard)(event['key'])
            walk['events'].append({**event, 'actual_seconds': round((fixture.benchmark_clock_ns() - start) / 1e9, 6)})
        walk['end'] = walk_clock()
        # The server still has to log where the player stopped.
        wait_until(walk['end']['tick_ns'] + WALK_SETTLE_NS)
        walk['status'] = 'COMPLETE'
    except (ValueError, KeyboardInterrupt) as error:
        walk['reason'] = str(error) or 'stopped from the terminal'
        raise ValueError(f"The walk was interrupted: {walk['reason']}") from error
    finally:
        for key in held:
            try:
                post_walk_key(hwnd, key, 'up')
            except ValueError:
                pass


def walk_position(moves, tick_ns):
    """Where the server log puts the player at a moment, or None when it cannot tell."""
    before = next((move for move in reversed(moves) if move['tick_ns'] <= tick_ns), None)
    if before is None or not before['moving']:
        return before and {key: before[key] for key in ('position', 'facing')}
    after = next((move for move in moves if move['tick_ns'] > tick_ns), None)
    if after is None or after['tick_ns'] - before['tick_ns'] > WALK_MOVE_GAP_NS:
        return None
    share = (tick_ns - before['tick_ns']) / (after['tick_ns'] - before['tick_ns'])
    return {'position': [round(a + (b - a) * share, 3) for a, b in zip(before['position'], after['position'])],
            'facing': before['facing']}


def walk_moves(lines):
    moves = []
    for line in lines:
        if match := re.match(r'PLAYER_SPAWN map=(\d+) position=\(([^)]+)\)', line):
            *position, facing = map(float, match[2].split(','))
            moves = [{'tick_ns': 0, 'map': int(match[1]), 'position': position, 'facing': facing, 'moving': False}]
        elif match := re.match(r'PLAYER_MOVE tick_ns=(\d+) map=(\d+) position=(\S+) facing=(\S+) flags=(\w+) ', line):
            moves.append({'tick_ns': int(match[1]), 'map': int(match[2]), 'position': [float(value) for value in match[3].split(',')],
                          'facing': float(match[4]), 'moving': bool(int(match[5], 16) & WALK_MOVING_FLAGS)})
    return moves


def write_walk_manifest(args, output, report):
    """Save walk-manifest.json beside the copied logs. Raises when a finished walk is missing what a comparison needs."""
    route, walk = args.walk_route, report.get('walk') or {'status': 'FAILED', 'reason': report.get('error', 'the walk never started')}
    device = next((match for line in live.log_lines(output / 'northlight.vulkan.log') if (match := re.search(
        r'DEVICE \w+ gpu="([^"]*)" vendor=(\w+) device=(\w+) driver=(\w+)', line))), None)
    manifest = {**walk, 'scene': report['scene'], 'route': route, 'route_sha256': route['sha256'],
                'build_id': (report.get('runtime_sha256') or {}).get('northlight/northlight.vulkan.dll'),
                'hardware': dict(zip(('gpu', 'vendor', 'device'), device.groups())) if device else None,
                'driver': device[4] if device else None,
                'weather': tideglass_receipt.weather(args), 'gi_ray_query': getattr(args, 'gi_ray_query', None),
                **{key: report.get(key) for key in ('run_id', 'case', 'resolution', 'msaa', 'locale', 'desktop', 'effects_requested',
                                                    'evidence_family', 'world_minute', 'client_sha256', 'runtime_sha256',
                                                    'graphics_sha256', 'settings')}}
    moves = walk_moves(live.log_lines(output / 'server.log'))
    if start := walk.get('start'):
        marks = [('start', 0), *((f'{mark:g}', mark) for mark in route['checkpoints'])]
        ticks = [(name, start['tick_ns'] + int(mark * 1e9)) for name, mark in marks]
        if 'end' in walk:
            ticks.append(('end', walk['end']['tick_ns'] + WALK_SETTLE_NS))
        manifest['positions'] = [{'checkpoint': name, 'tick_ns': tick, **(walk_position(moves, tick) or {'position': None, 'facing': None})}
                                 for name, tick in ticks]
    if walk['status'] == 'COMPLETE':
        missing = [name for name in ('build_id', 'hardware', 'driver') if not manifest[name]]
        missing += [f"position at {row['checkpoint']}" for row in manifest['positions'] if row['position'] is None]
        if not any(move['moving'] and move['tick_ns'] >= start['tick_ns'] for move in moves):
            missing.append('player movement')
        if missing:
            manifest.update(status='FAILED', reason='not recorded: ' + ', '.join(missing))
    live.write_json(output / 'walk-manifest.json', manifest)
    report['walk'] = {'status': manifest['status'], 'manifest': 'walk-manifest.json'}
    if manifest['status'] != 'COMPLETE':
        raise ValueError(f"The walk cannot be compared: {manifest['reason']}")


def explore_client(process, server, server_log, window_class, timeout, *, route=None, walk=None):
    """Log in, then play the route, or leave the client to the player until they close it."""
    start = time.monotonic()
    actions, focused, spawned = {}, False, False
    while process.poll() is None:
        if server.poll() is not None:
            raise ValueError('The loopback fixture stopped. See server.log')
        if spawned:
            time.sleep(.5)
            continue
        now = time.monotonic()
        events = live.log_lines(server_log)
        if any(line.startswith('PLAYER_SPAWN ') for line in events):
            spawned = True
            if route:
                print(f"WALKING: leave the game window in front for {route['warmup_seconds'] + route['events'][-1]['seconds']:g} seconds.",
                      flush=True)
                hwnd = next(iter(live.process_windows(process.pid, window_class)), None)
                walk_client(process, server, hwnd, route, walk)
                return
            print('EXPLORING: enter .photo help in Say chat for travel, weather, time and flight. Close the game to finish.',
                  flush=True)
            continue
        if now - start >= timeout:
            raise ValueError(f'The client did not enter the world within {timeout}s')
        if hwnd := next(iter(live.process_windows(process.pid, window_class)), None):
            focused = focused or live.focus_private_window(hwnd)
            live.advance_login(hwnd, events, actions, start, now, slow_login=True)
        time.sleep(.1)
    if not spawned:
        raise ValueError('The client closed before it entered the world')


def measure(args, scene, output, client, report):
    game, launch_flag, window_class = CASES[args.case]
    world, count = SCENES[scene]
    menu_weather = getattr(args, 'menu_weather', False)
    menu_race = {'human': 1, 'orc': 2, 'dwarf': 3, 'night-elf': 4}.get(getattr(args, 'menu_backdrop', None))
    if menu_weather:
        menu_race = 3
    command = [sys.executable, '-u', fixture.__file__, '--auth-port', '0', '--scene', world, *server_mode(args)]
    if (custom_spawn := getattr(args, 'spawn', None)) is not None:
        command.append('--spawn=' + ','.join(str(value) for value in custom_spawn))
    if (spawn_map := getattr(args, 'spawn_map', None)) is not None:
        command += ['--spawn-map', str(spawn_map[0])]
    westfall = None
    if getattr(args, 'westfall_npcs', None):
        from forever_m2_fixture import WestfallCrowd
        westfall = WestfallCrowd(args.westfall_npcs)
        command += ['--westfall-npcs', str(args.westfall_npcs.resolve())]
    stress = scene == stress_route.SCENE
    if stress:
        roster = stress_route.catalog(client, args.locale)
        catalog_path = output / 'stress-roster.json'
        live.write_json(catalog_path, roster)
        command += ['--flying', '--stress-roster', str(catalog_path), '--stress-laps', str(args.stress_laps)]
        report['stress_roster_sha256'] = live.digest(catalog_path)
    mesh_travel = getattr(args, 'mesh_travel', False)
    if mesh_travel or world in FLYING_WORLDS:
        command.append('--flying')
    if mesh_travel:
        travel_signal = (output / 'mesh-travel.request').resolve()
        command.extend(('--mesh-travel', str(travel_signal)))
    if getattr(args, 'rain', False):
        command.append('--rain')
    if getattr(args, 'snow', False):
        command.append('--snow')
    if getattr(args, 'sand', False):
        command.append('--sand')
    if getattr(args, 'weather', None):
        command += ['--weather', args.weather]
    if getattr(args, 'spell_visual_kit', None) is not None:
        command += ['--spell-visual-kit', str(args.spell_visual_kit)]
    if getattr(args, 'world_minute', fixture.WORLD_MINUTE) != fixture.WORLD_MINUTE:
        command += ['--world-minute', str(args.world_minute)]
    if menu_race:
        command += ['--menu-race', str(menu_race)]
    if world == 'crowd':
        command += ['--crowd-size', str(count)]
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(('DXVK_', 'GX_VULKAN_', 'WOW_DEV_', 'NORTHLIGHT_'))}
    if getattr(args, 'cache_placement', None):
        env['NORTHLIGHT_CACHE_PLACEMENT'] = args.cache_placement
    if getattr(args, 'shadow_stats', False):
        env['NORTHLIGHT_SHADOW_STATS'] = '1'
    if getattr(args, 'cpu_simd', None):
        env['NORTHLIGHT_CPU_SIMD'] = args.cpu_simd
    if getattr(args, 'disable_crowd_culling', False):
        env['NORTHLIGHT_CROWD_CULLING'] = '0'
    if getattr(args, 'profile_crowd_entry', None):
        env['NORTHLIGHT_CROWD_ENTRY'] = args.profile_crowd_entry
    if getattr(args, 'profile_m2_admission', None):
        env['NORTHLIGHT_M2_ADMISSION'] = args.profile_m2_admission
    if getattr(args, 'profile_m2_pose', None):
        env['NORTHLIGHT_M2_POSE'] = args.profile_m2_pose
    if getattr(args, 'profile_m2_pages', None):
        env['NORTHLIGHT_M2_PAGES'] = args.profile_m2_pages
    if getattr(args, 'profile_m2_packet', None):
        env['NORTHLIGHT_MODEL_PACKET'] = args.profile_m2_packet
    if getattr(args, 'profile_crowd_plan', False):
        env['NORTHLIGHT_CROWD_PLAN'] = '1'
        report['profile_crowd_plan'] = True
    if getattr(args, 'profile_crowd_video', None):
        env['NORTHLIGHT_CROWD_VIDEO'] = str(output / 'crowd-1920x1080.bgra')
    if args.case == 'x64-d3d11' and scene == 'felwood' and args.effects != 0:
        env['NORTHLIGHT_D3D11_REGIONAL_SLIME_WITNESS'] = '1'
    if mesh_travel:
        env['NORTHLIGHT_D3D11_BVH_TRAVEL'] = '1'
    for option, variable in (('profile_updates', 'NORTHLIGHT_PROFILE_UPDATES'),
                             ('profile_d3d11_fog', 'NORTHLIGHT_D3D11_PROFILE_FOG'),
                             ('profile_d3d11_color_chain', 'NORTHLIGHT_D3D11_PROFILE_COLOR_CHAIN'),
                             ('shader_top', 'NORTHLIGHT_PROFILE_SHADER_TOP'), ('shader_pair', 'NORTHLIGHT_PROFILE_SHADER_PAIR'),
                             ('shader_spans', 'NORTHLIGHT_PROFILE_SHADER_SPANS'),
                             ('shader_pixels', 'NORTHLIGHT_PROFILE_SHADER_PIXELS'),
                             ('shader_clock', 'NORTHLIGHT_PROFILE_SHADER_CLOCK'),
                             ('shader_material', 'NORTHLIGHT_PROFILE_SHADER_MATERIAL'),
                             ('profile_game_scene', 'NORTHLIGHT_PROFILE_GAME_SCENE'),
                             ('profile_crowd_visibility', 'NORTHLIGHT_CROWD_VISIBILITY'),
                             ('dxvk_instancing', 'NORTHLIGHT_DXVK_INSTANCING'),
                             ('normal_palette', 'NORTHLIGHT_NORMAL_PALETTE')):
        if value := getattr(args, option, None):
            env[variable] = '1' if value is True else str(value)
            report.setdefault('profile_options', {})[variable] = env[variable]
    if args.d3d11_direct_composite is not None:
        env['NORTHLIGHT_D3D11_DIRECT_COMPOSITE'] = '1' if args.d3d11_direct_composite else '0'
        report['d3d11_direct_composite'] = args.d3d11_direct_composite
    if getattr(args, 'd3d11_fog_tiles', False):
        env['NORTHLIGHT_D3D11_FOG_TILES'] = '1'
        report['d3d11_fog_tiles'] = True
    private = args.desktop == 'private'
    if getattr(args, 'm2_material_runs', False) or getattr(args, 'm2_sampler_deltas', False):
        env['NORTHLIGHT_M2_MATERIAL_RUNS'] = '2' if getattr(args, 'm2_sampler_deltas', False) else '1'
        report['m2_material_runs'] = True
        report['m2_sampler_deltas'] = env['NORTHLIGHT_M2_MATERIAL_RUNS'] == '2'
    if getattr(args, 'm2_uploads', None):
        env['NORTHLIGHT_M2_UPLOADS'] = '1' if args.m2_uploads == 'on' else 'rotate'
    if getattr(args, 'm2_capture_audit', False):
        env.update(NORTHLIGHT_M2_INDEX_BUDGET='audit', NORTHLIGHT_PARTICLE_MATERIAL='audit')
    if getattr(args, 'm2_engine_mode', None):
        env.update(engine_overrides(args.m2_engine_mode))
    if getattr(args, 'geometry_handoff', None):
        env['NORTHLIGHT_GEOMETRY_HANDOFF'] = args.geometry_handoff
    if getattr(args, 'm2_receiver', None):
        env['NORTHLIGHT_M2_RECEIVER'] = {'combined': '1', 'rotate': 'rotate', 'audit': 'audit', 'verify': 'verify'}[args.m2_receiver]
        report['m2_receiver'] = args.m2_receiver
    if getattr(args, 'replay_work', None):
        env['NORTHLIGHT_REPLAY_WORK'] = '1' if args.replay_work == 'on' else args.replay_work
        report['replay_work'] = args.replay_work
    if getattr(args, 'replay_work', None) or getattr(args, 'replay_seconds', 10) != 10:
        report['replay_seconds'] = getattr(args, 'replay_seconds', 10)
    if getattr(args, 'm2_producer', None):
        env['NORTHLIGHT_M2_PRODUCER'] = args.m2_producer
        report['m2_producer'] = args.m2_producer
    if getattr(args, 'draw_packets', None):
        env['NORTHLIGHT_DRAW_PACKETS'] = 'rotate' if args.draw_packets == 'rotate' else '1'
        report['draw_packets'] = args.draw_packets
    if getattr(args, 'm2_draw_batch', None):
        env['NORTHLIGHT_M2_DRAW_BATCH'] = {'original': '0', 'packed': '1', 'rotate': 'rotate'}[args.m2_draw_batch]
        report['m2_draw_batch'] = args.m2_draw_batch
    if getattr(args, 'm2_material_mode', None):
        env['NORTHLIGHT_M2_MATERIAL_RUNS'] = '0' if args.m2_material_mode == 'off' else args.m2_material_mode
        report['m2_material_mode'] = args.m2_material_mode
    if getattr(args, 'm2_early_normal_refusal', False):
        env['NORTHLIGHT_M2_EARLY_NORMAL_REFUSAL'] = '1'
        report['m2_early_normal_refusal'] = True
    if getattr(args, 'profile_mrt_runs', False):
        env['NORTHLIGHT_PROFILE_MRT_RUNS'] = str((output / 'mrt-runs.csv').resolve())
    if (stress or getattr(args, 'present_intervals', False) or getattr(args, 'profile_mrt_runs', False)) and args.case in PRESENT_CASES:
        env['NORTHLIGHT_BENCHMARK_PRESENT' if args.case in PRESENT_TRACE_CASES else 'NORTHLIGHT_FRAME_INTERVALS'] = '1'
    if stress or (scene == 'crowd128' and getattr(args, 'stress_require_recovery', False)):
        env['NORTHLIGHT_STRESS_ROUTE'] = '1'
    private_native = private and args.case.startswith('native-')
    scripted_login = private_native and launch_flag == '-d3d9ex'
    if private:
        env['NORTHLIGHT_TEST_PRIVATE_DESKTOP'] = '1'
    if scripted_login:
        # The linked dev harness fills the test form without depending on desktop keyboard routing.
        env['WOW_DEV_HARNESS'] = '1'
        env['WOW_DEV_AUTOLOGIN'] = b'|'.join((fixture.ACCOUNT, fixture.PASSWORD, fixture.PLAYER.rstrip(b'\0'))).decode('ascii')
        report['fixture_login'] = 'Lua'
    if args.dxvk_adapter:
        env['DXVK_FILTER_DEVICE_NAME'] = args.dxvk_adapter
    if launch_flag == '-vulkan':
        for key in ('VK_LAYER_PATH', 'VK_ADD_LAYER_PATH', 'VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE',
                    'VK_LOADER_LAYERS_ALLOW', 'VK_LOADER_LAYERS_DISABLE'):
            env.pop(key, None)
        env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~' if args.case == 'x64-vklayer' else '~implicit~,VK_LAYER_NORTHLIGHT'
        if getattr(args, 'water_snapshot', False):
            env['NORTHLIGHT_VKLAYER_WATER_SNAPSHOT'] = '1'
        if args.case == 'x64-vklayer':
            if args.render_profile:
                env['NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD'] = str(LAYER_TIMING_PERIOD)
            if args.validation:
                env['VK_LOADER_LAYERS_ENABLE'] = vk_validation.NORTHLIGHT_LAYER
                vk_validation.enable(env, output / VALIDATION_LOG)
                report['vulkan_validation'] = {'log': VALIDATION_LOG}
            if getattr(args, 'stock_spell_fog', None) is not None:
                if getattr(args, 'spell_visual_kit', None) is not None:
                    env['NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE'] = str(args.stock_spell_fog)
            if getattr(args, 'require_water_reflections', False):
                env['NORTHLIGHT_VKLAYER_TIDEGLASS_REFLECTION_VIEW'] = '1'
            elif getattr(args, 'require_static_mirror', False):
                env['NORTHLIGHT_VKLAYER_TIDEGLASS_REFLECTION_VIEW'] = '6'
        if args.case == 'x64-vklayer' and scene == 'aurora' and getattr(args, 'require_aurora', False):
            env['NORTHLIGHT_VKLAYER_AURORA_CAPTURE'] = '1'
        layer_environment(env, args)
        env.update(GX_VULKAN_SHADERS=str(args.vulkan_shaders),
                   NORTHLIGHT_VULKAN_SCRGB=str(int(args.case == 'native-vulkan-hdr')))
        if args.render_profile:
            env['NORTHLIGHT_TEST_VULKAN_DENSE_PROFILE'] = '1'
        report['runtime_sha256']['Vulkan manifest.txt'] = live.digest(args.vulkan_shaders / 'manifest.txt')
    report['graphics_preset_sha256'] = live.digest(args.graphics)
    graphics = args.graphics.read_text(encoding='utf-8-sig')
    installed_config = args.client / 'WTF' / 'Config.wtf'
    consent = re.compile(r'SET (?:readTOS|readEULA|readTerminationWithoutNotice) "[01]"', re.I)
    profile_lines = [line for line in graphics.splitlines() if not consent.fullmatch(line)]
    if args.case in ('stock-vulkan', 'x64-vklayer'):
        profile_lines.append('SET gxDxgiPresent "0"')
    if layer_shadows_requested(args):
        profile_lines = stage_native_shadow_quality(profile_lines)
        report['client_shadow_quality'] = 0
    config = live.graphics_profile('\n'.join(profile_lines), args.resolution, args.msaa, args.locale, args.maximize)
    if installed_config.is_file():
        config += ''.join(line + '\n' for line in installed_config.read_text(encoding='utf-8-sig').splitlines()
                          if consent.fullmatch(line))
    config += 'SET lastCharacterIndex "1"\nSET checkAddonVersion "0"\n'
    screenshot = args.case in GAME_SCREENSHOT_CASES and getattr(args, 'capture_frame', False)
    if screenshot:
        (client / 'Screenshots').mkdir()
        config += 'SET screenshotFormat "tga"\n'
    if scene in ('underwater', 'sewers') or stress:
        config += 'SET cameraWaterCollision "0"\n'
    if stress:
        config += 'SET gxFixLag "0"\nSET UnitNameFriendlyNPC "1"\n'
        cache_mib = args.stress_texture_cache_mib
        if cache_mib is None and game == 'Wow.exe':
            cache_mib = 128
        if cache_mib is not None:
            config = re.sub(r'(?im)^SET gxTextureCacheSize "[^"]*"\r?\n', '', config)
            config += f'SET gxTextureCacheSize "{cache_mib}"\n'
        report['stress_texture_cache_mib'] = cache_mib
    if private_native:
        config = re.sub(r'(?im)^SET hwDetect "[^"]*"\r?\n', '', config)
        config += 'SET hwDetect "0"\n'
    if launch_flag == '-vulkan':
        hdr = int(args.case == 'native-vulkan-hdr')
        config += f'SET visuals "0"\nSET lumenveil "0"\nSET northlightVulkanHdr "{hdr}"\n'
    setup = output / 'graphics.wtf'
    setup.write_bytes(config.encode('utf-8'))
    report['graphics_sha256'] = live.digest(setup)

    server_log = output / 'server.log'
    with ExitStack() as cleanup:
        with server_log.open('xb') as log:
            server = subprocess.Popen(command, cwd=output, stdout=log, stderr=subprocess.STDOUT,
                                      creationflags=subprocess.CREATE_NO_WINDOW)
        cleanup.callback(stop_server, server)
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline and server.poll() is None:
            if ready := re.search(r'^READY auth=(\d+) world=(\d+)$', '\n'.join(live.log_lines(server_log)), re.M):
                break
            time.sleep(.1)
        else:
            raise ValueError('The loopback fixture did not start. See server.log')
        endpoint = f'127.0.0.1:{ready[1]}'
        config_path = client / 'WTF' / 'Config.wtf'
        config_path.parent.mkdir()
        launch_config = live.runtime_client_config(config.encode('utf-8'), endpoint)
        config_path.write_bytes(launch_config)
        if getattr(args, 'walk_route', None):
            bindings = config_path.parent / 'Account' / fixture.ACCOUNT.decode('ascii') / 'bindings-cache.wtf'
            bindings.parent.mkdir(parents=True)
            bindings.write_bytes(WALK_BINDINGS)
        (output / 'launch-Config.wtf').write_bytes(launch_config)
        (client / live.realmlist_path(args.locale)).write_text(live.realmlist_config(endpoint), encoding='ascii')

        verify_launched_client(client / game, report)
        argv = [str(client / game)] + ([launch_flag] if launch_flag else [])
        if args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False):
            env['NORTHLIGHT_D3D11_FRAME_CAPTURE'] = str(output.resolve())
        console = output / 'client.stdout'
        if args.desktop == 'private':
            from northrend_private_desktop import Desktop
            desktop = Desktop()
            cleanup.callback(desktop.close)
            process = desktop.launch(argv, client, env, console)
            cleanup.callback(process.close)
            report['private_desktop'] = desktop.name
        else:
            desktop = None
            startup = subprocess.STARTUPINFO(dwFlags=subprocess.STARTF_USESHOWWINDOW,
                                             wShowWindow=5 if args.desktop == 'foreground' else 4)
            with console.open('xb') as log:
                process = subprocess.Popen(argv, cwd=client, env=env, stdout=log, stderr=subprocess.STDOUT,
                                           creationflags=subprocess.CREATE_NO_WINDOW, startupinfo=startup)
        cleanup.callback(live.close_client, process)
        if getattr(args, 'explore', False):
            try:
                route = getattr(args, 'walk_route', None)
                walk = report.setdefault('walk', {}) if route else None
                explore_client(process, server, server_log, window_class, args.timeout, route=route, walk=walk)
            except KeyboardInterrupt:
                print('Closing the game.', flush=True)
            return
        if stress:
            memory, close_memory = stress_route.memory_reader(process.pid)
            cleanup.callback(close_memory)
            memory_file = cleanup.enter_context((output / 'process-memory.csv').open('x', encoding='ascii', newline=''))
            memory_rows = csv.writer(memory_file)
            memory_rows.writerow(('qpc_ns', 'private_commit_bytes', 'peak_commit_bytes', 'working_set_bytes'))
            next_memory = 0.
        start = time.monotonic()
        user = ctypes.windll.user32
        user.GetForegroundWindow.restype = wintypes.HWND
        actions, focus, events = {}, [], []
        report['login_actions'] = actions
        expected_size = tuple(map(int, args.resolution.split('x')))
        foreground = args.desktop == 'foreground'
        placed = None
        next_placement = start
        spawned = armed = command_capture = False
        menu_ready_at = None
        login_start = start
        wait_shader = private and args.case == 'x64-d3d11'
        if wait_shader:
            # Compiling the first D3D11 shader set can outlast the login
            # delay. A subsequent Enter cannot replace missing keystrokes.
            login_start += min(40, max(0, args.timeout - 45))
        if private_native and not scripted_login:
            # A cold linked client can create its window long before the login form.
            login_start += min(48, args.timeout - 42)
        menu_start_ns = menu_end_ns = menu_shot_after_ns = None
        menu_shot_moved = False
        while process.poll() is None and time.monotonic() - start < args.timeout:
            if desktop:
                desktop.confirm_inactive()
            hwnd = next(iter(live.process_windows(process.pid, window_class)), None)
            now = time.monotonic()
            events = live.log_lines(server_log)
            if menu_race and menu_ready_at is None and 'CHAR_LIST' in events:
                menu_ready_at = now + 12
            if menu_race and menu_ready_at is not None:
                if menu_start_ns is None and now >= menu_ready_at - 10:
                    menu_start_ns = fixture.benchmark_clock_ns()
                if menu_end_ns is None and now >= menu_ready_at - 2:
                    menu_end_ns = fixture.benchmark_clock_ns()
                    if args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False):
                        (output / 'menu.request').touch()
                    elif screenshot and hwnd and args.case in ('x64-vklayer', 'x64-dxvk') and menu_shot_after_ns is None:
                        menu_shot_after_ns = time.time_ns()
                        user.PostMessageW(hwnd, 0x0100, 0x2C, 0)
                        user.PostMessageW(hwnd, 0x0101, 0x2C, 0)
                if menu_shot_after_ns is not None and not menu_shot_moved and now >= menu_ready_at - 0.5:
                    if list((client / 'Screenshots').glob('WoWScrnShot_*.tga')):
                        report.setdefault('menu', {})['screenshot'] = move_menu_screenshot(
                            client / 'Screenshots', output / 'menu-screenshots', output / 'menu-screenshot.png',
                            args.resolution, menu_shot_after_ns)
                        menu_shot_moved = True
                if screenshot and now >= menu_ready_at and not menu_shot_moved:
                    if now >= menu_ready_at + 8:
                        raise ValueError('The client did not save a character selection screenshot before world entry')
                    time.sleep(0.05)
                    continue
            if private_native and not spawned and any('GlueXML is modified or corrupt' in line
                                                      for line in live.log_lines(client / 'Logs/GlueXML.log')):
                raise ValueError('The linked client rejected the staged interface. Use --data with the original archives for this locale.')
            spawned = spawned or any(line.startswith('PLAYER_SPAWN ') for line in events)
            armed = armed or any(line.startswith('BENCH_ARM ') for line in events)
            spell_capture = getattr(args, 'spell_visual_kit', None) is not None and any(
                line.startswith('SPELL_VISUAL_SENT ') for line in events)
            aurora_capture = scene == 'aurora' and getattr(args, 'require_aurora', False)
            if armed and args.case == 'x64-vklayer' and (aurora_capture or spell_capture) and not command_capture:
                (client / 'northlight' / 'capture.request').touch()
                command_capture = True
            if armed and args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False) and not (output / 'capture.request').exists():
                (output / 'capture.request').touch()
            if hwnd:
                report['runtime']['window_class'] = window_class
                if scripted_login and 'REALM_LIST_SENT' in events and not report.get('private_input_focus'):
                    report['private_input_focus'] = desktop.focus_window(hwnd)
                if desktop and not scripted_login and 'login' not in actions:
                    if wait_shader and any('Northlight D3D11 shader warm-up passed=' in line
                                           for line in live.log_lines(client / 'ReShade.log')):
                        wait_shader = False
                        report['private_shader_ready'] = now - start
                        login_start = min(login_start, max(start, now - 5))
                    if private_native and 'private_glue_ready' not in report and any(
                        'OnFrameScriptInitialized (glue state)' in line
                        for line in live.log_lines(client / 'Logs' / 'Extensions.log')
                    ):
                        report['private_glue_ready'] = now - start
                        login_start = min(login_start, max(start, now - 5))
                    if now >= login_start + 7:
                        report['private_input_focus'] = desktop.focus_window(hwnd)
                # Windows can deny activation during the login-to-world transition.
                # Retry in the warm-up only, before the measurement starts.
                placement_open = (not any(line.startswith('BENCH phase=start ') for line in events)
                                  if foreground else spawned and not armed)
                if (not desktop and placement_open and now >= next_placement and
                        (hwnd != placed or (user.GetForegroundWindow() == hwnd) != foreground)):
                    if foreground:
                        live.focus_private_window(hwnd)
                    else:
                        park_window(user, hwnd)
                    placed = hwnd
                    next_placement = now + 1
                focus.append((fixture.benchmark_clock_ns(), user.GetForegroundWindow() == hwnd,
                              live.window_extent(hwnd, client=True)))
                enter_world = not scripted_login and (not menu_race or (menu_ready_at is not None and now >= menu_ready_at))
                live.advance_login(hwnd, events, actions, login_start, now, enter_world=enter_world,
                                   slow_login=True, submit_credentials=not scripted_login)
            elif spawned:
                focus.append((fixture.benchmark_clock_ns(), False, None))
            elif desktop and now >= next_placement:
                next_placement = now + 1
                if failure := startup_display_failure(process.pid):
                    report['startup_dialog'] = failure
                    raise ValueError(f'Client startup failed on the inactive desktop ({failure})')
            if stress:
                if now >= next_memory:
                    next_memory = now + 1
                    if sample := memory():
                        memory_rows.writerow(sample)
                crash = next((client / 'Errors').glob('* Error.txt'), None)
                if crash:
                    text = crash.read_text(encoding='ascii', errors='replace')
                    requested = re.search(r'Requested (\d+) bytes of memory', text)
                    source = re.search(r'^File:\s*(.+)$', text, re.M)
                    report['stress_crash'] = {'file': source[1].strip() if source else None,
                                              'requested_bytes': int(requested[1]) if requested else None,
                                              'last_event': events[-1] if events else None}
                    detail = f' requesting {requested[1]} bytes' if requested else ''
                    raise ValueError(f'The stress client crashed{detail}. See stress_crash and server.log')
            if 'BENCH_PAYLOAD complete' in events:
                break
            time.sleep(.1)
        else:
            last_event = events[-1] if events else 'none'
            raise ValueError(f'Client exited or did not finish timing within {args.timeout}s (last event: {last_event})')
        report['runtime']['d3d9on12_loaded'] = gameplay_runtime.d3d9on12_loaded(process.pid)
        if stress:
            markers = stress_route.phase_markers(events, args.stress_laps, roster)
            start_ns, end_ns = markers[0][1]['ready'][0], markers[-1][1]['depart'][0]
            check_window(report, [(focused, size) for tick, focused, size in focus if start_ns <= tick <= end_ns],
                         expected_size, foreground=foreground)
            deadline = time.monotonic() + 25
            while True:
                lines = present_log(client, args.case)
                if stress_route.present_rows(lines, end_ns, fixture.benchmark_clock_ns(), foreground) or time.monotonic() >= deadline:
                    break
                time.sleep(.2)
            collect_stress(args, output, report, lines, markers)
            if args.case == 'x64-vklayer':
                layer_snapshot(client, process)
                validation_report(args, output, report)
            return
        timing, frames = read_timing(events, scene, getattr(args, 'replay_seconds', 10), westfall=westfall)
        ticks = timing['phase_tick_ns']
        observed = [(focused, size) for tick, focused, size in focus if ticks['start'] <= tick <= ticks['done']]
        check_window(report, observed, expected_size, foreground=foreground)
        report.update(timing)
        report['timing_scope'] = 'Lua OnUpdate intervals'
        with (output / 'frame-times.csv').open('x', encoding='ascii', newline='') as file:
            rows = csv.writer(file)
            rows.writerow(('frame', 'game_frame_ms'))
            rows.writerows(enumerate(frames, 1))
        if mesh_travel:
            report['mesh_travel'] = d3d11_mesh_travel(process, world, travel_signal, server_log,
                                                    client / 'ReShade.log', args.timeout,
                                                    spawn=getattr(args, 'spawn', None))
        if args.case == 'x64-vklayer':
            layer_snapshot(client, process)
            validation_report(args, output, report)
        if screenshot:
            # Fixture phase ticks use QPC. Compare the file's wall timestamp to the same endpoint.
            done_ns = time.time_ns() - (fixture.benchmark_clock_ns() - ticks['done'])
            report['frame_images'] = {'game_screenshot': game_screenshot(
                client / 'Screenshots', output / 'game-screenshot.png', args.resolution, done_ns)}
            if getattr(args, 'check_player_shadow', False):
                report['player_shadow'] = crowd_shadow_contrast(output / 'game-screenshot.png')
        if args.case == 'x64-vklayer' and args.render_profile:
            wall_ns = time.time_ns() - fixture.benchmark_clock_ns()
            report['vklayer_pass_gpu'] = vklayer_pass_gpu(live.log_lines(client / 'northlight' / 'northlight.vulkan.log'),
                                                          wall_ns + ticks['start'], wall_ns + ticks['done'])
        elif launch_flag == '-vulkan' and args.render_profile:
            report['vulkan_effect_profile'] = vulkan_effect_profile(live.log_lines(client / live.LOG), ticks)
        if args.profile_d3d11_color_chain:
            report['d3d11_color_chain'] = d3d11_color_chain(live.log_lines(client / 'ReShade.log'), ticks, frames)
        if args.case in NORTHLIGHT_D3D9_CASES or (args.case in PRESENT_TRACE_CASES and (args.present_intervals or menu_race)):
            renderer_lines = present_log(client, args.case)
            if getattr(args, 'cpu_simd', None):
                report['cpu_simd'] = simd_evidence(renderer_lines, args.cpu_simd)
            if getattr(args, 'cache_placement', None):
                report['cache_placement'] = cache_placement_evidence(renderer_lines, args.cache_placement)
            if menu_race and menu_start_ns is not None and menu_end_ns is not None:
                menu_presents = present_timing(renderer_lines, {'start': menu_start_ns, 'done': menu_end_ns}, foreground=foreground)
                if menu_presents:
                    report.setdefault('menu', {})['present_timing'] = menu_presents[0]
            anchored = any(line.startswith('FRAME interval ') and ' lastQpc=' in line for line in renderer_lines)
            require_present_timing = anchored or getattr(args, 'present_intervals', False) or getattr(args, 'profile_mrt_runs', False)
            # A complete block holds 120 Presents. A slow crowd can take over
            # five seconds to publish the block containing the final marker.
            deadline = time.monotonic() + (20 if require_present_timing else 0)
            while True:
                presents = present_timing(renderer_lines, ticks, foreground=foreground)
                if presents or time.monotonic() >= deadline or process.poll() is not None:
                    break
                if desktop:
                    desktop.confirm_inactive()
                time.sleep(.1)
                renderer_lines = present_log(client, args.case)
            if not presents and require_present_timing:
                raise ValueError('Complete Present timing was unavailable in the renderer log')
            if presents:
                report['present_timing'], intervals = presents
                if getattr(args, 'm2_uploads', None):
                    report['upload_comparison'] = upload_comparison(
                        renderer_lines, report['present_timing'], intervals, args.m2_uploads)
                if getattr(args, 'm2_capture_audit', False):
                    report['capture_audit'] = capture_audit_evidence(renderer_lines, report['present_timing'])
                if getattr(args, 'm2_engine_mode', None):
                    report['engine_comparison'] = engine_evidence(renderer_lines, args.m2_engine_mode)
                    if args.m2_engine_mode in ('groups-rotate', 'pipeline-rotate'):
                        report['group_comparison'] = producer_comparison(
                            renderer_lines, report['present_timing'], intervals, lights=False, groups=True)
                    if args.m2_engine_mode == 'lights-rotate':
                        report['light_comparison'] = producer_comparison(
                            renderer_lines, report['present_timing'], intervals, lights=True)
                    if args.m2_engine_mode == 'heads-rotate':
                        report['head_comparison'] = particle_head_comparison(
                            renderer_lines, report['present_timing'], intervals)
                if getattr(args, 'geometry_handoff', None):
                    report['geometry_comparison'] = geometry_comparison(
                        renderer_lines, report['present_timing'], intervals, args.geometry_handoff)
                if getattr(args, 'm2_receiver', None):
                    report['receiver_comparison'] = receiver_comparison(
                        renderer_lines, report['present_timing'], intervals, args.m2_receiver)
                if getattr(args, 'replay_work', None):
                    report['replay_comparison'] = replay_comparison(
                        renderer_lines, report['present_timing'], intervals, args.replay_work,
                        verify=getattr(args, 'm2_receiver', None) == 'verify')
                    if args.replay_work in ('batch', 'batch-rotate', 'instances', 'instances-rotate', 'direct', 'direct-rotate'):
                        check_model_batches(report['receiver_comparison'], report['replay_comparison'])
                # Check the shipped startup path with no diagnostic overrides.
                if (getattr(args, 'engine_mode', None) == 'accelerated'
                        and args.case == 'x86-dxvk' and scene == 'crowd512' and args.effects == 1
                        and not args.render_profile and not args.dxvk2 and not args.m2_receiver and not args.replay_work):
                    report['receiver_comparison'] = receiver_comparison(
                        renderer_lines, report['present_timing'], intervals, 'combined')
                    report['replay_comparison'] = replay_comparison(
                        renderer_lines, report['present_timing'], intervals, 'direct')
                    check_model_batches(report['receiver_comparison'], report['replay_comparison'])
                if getattr(args, 'm2_producer', None):
                    report['producer_comparison'] = model_producer_comparison(
                        renderer_lines, report['present_timing'], intervals, args.m2_producer)
                if getattr(args, 'draw_packets', None):
                    report['draw_packet_comparison'] = draw_packet_comparison(
                        renderer_lines, report['present_timing'], intervals, args.draw_packets)
                    if getattr(args, 'replay_work', None) == 'instances':
                        report['packed_instance_issues'] = packed_instance_issues(
                            report['replay_comparison'], args.draw_packets)
                if getattr(args, 'm2_draw_batch', None):
                    report['draw_batch_comparison'] = draw_batch_comparison(
                        renderer_lines, report['present_timing'], intervals, args.m2_draw_batch)
                if getattr(args, 'm2_material_mode', None) == 'rotate':
                    report['m2_material_comparison'] = material_run_comparison(
                        renderer_lines, report['present_timing'], intervals)
                if scene in ('crowd128', 'crowd512'):
                    workload = crowd_workload_samples(renderer_lines, report['present_timing'])
                    if workload:
                        report['crowd_workload_samples'] = workload
                with (output / 'present-frame-times.csv').open('x', encoding='ascii', newline='') as file:
                    rows = csv.writer(file)
                    rows.writerow(('present', 'interval_ms'))
                    rows.writerows(intervals)
                if getattr(args, 'profile_crowd_video', False):
                    report['crowd_video'] = crowd_video_report(renderer_lines, output)
                if getattr(args, 'profile_m2_packet', None):
                    report['m2_packet'] = model_packet_report(renderer_lines, report['present_timing'], args.profile_m2_packet)
                    if args.profile_m2_packet == 'rotate':
                        report['m2_packet']['comparison'] = m2_admission_pairs(intervals, 'submit')
                if getattr(args, 'profile_m2_admission', None):
                    report['m2_admission'] = m2_admission_report(
                        renderer_lines, report['present_timing'], args.profile_m2_admission)
                    if args.profile_m2_admission == 'rotate':
                        report['m2_admission']['comparison'] = m2_admission_pairs(intervals)
                if getattr(args, 'profile_m2_pose', None):
                    report['m2_pose'] = m2_pose_report(renderer_lines, report['present_timing'], args.profile_m2_pose)
                    if args.profile_m2_pose == 'rotate':
                        report['m2_pose']['comparison'] = m2_admission_pairs(intervals, 'reuse')
                if getattr(args, 'profile_m2_pages', None):
                    report['m2_pages'] = m2_page_report(renderer_lines, report['present_timing'], args.profile_m2_pages)
                    if args.profile_m2_pages == 'rotate':
                        report['m2_pages']['comparison'] = m2_admission_pairs(intervals, 'batch')
                if getattr(args, 'profile_crowd_entry', None):
                    report['crowd_entry'] = crowd_entry_report(renderer_lines, report['present_timing'], args.profile_crowd_entry)
                    if getattr(args, 'profile_crowd_plan', False):
                        report['crowd_plan'] = crowd_plan_report(renderer_lines, report['present_timing'])
                    if getattr(args, 'profile_crowd_pipeline', None):
                        if any(report[k]['frames'] != report['present_timing']['frames']
                               for k in ('crowd_entry', 'crowd_plan', 'm2_admission', 'm2_pose')):
                            raise ValueError('Incomplete crowd pipeline coverage')
                        report['crowd_pipeline'] = args.profile_crowd_pipeline
                        if report['m2_pose']['total']['unknown']:
                            raise ValueError('Unverified pose bounds in the combined crowd audit')
                if getattr(args, 'profile_crowd_visibility', False):
                    report['crowd_visibility'] = crowd_visibility(renderer_lines, report['present_timing'])
                    report['crowd_visibility']['early'] = early_crowd_visibility(renderer_lines, report['present_timing'])
                    report['crowd_visibility']['packed'] = early_crowd_visibility(renderer_lines, report['present_timing'], packed=True)
                if scene == 'crowd128' and getattr(args, 'stress_require_recovery', False):
                    report['crowd_recovery'] = stress_route.crowd_effects(renderer_lines, intervals)
                    missing = report['crowd_recovery']['missing_at_end']
                    if missing:
                        raise ValueError('Missing late Dalaran render samples for ' + ', '.join(missing))
                if scene == 'crowd128' and (getattr(args, 'stress_crowd', False) or
                                            getattr(args, 'stress_require_recovery', False)):
                    check_stress_crowd(report['present_timing'], args.stress_max_frame_ms)
                if getattr(args, 'profile_mrt_runs', False):
                    import analyze_mrt_runs
                    capture = output / 'mrt-runs.csv'
                    if not capture.is_file():
                        raise ValueError('MRT run census unavailable. Use a --profile-symbols D3D9 proxy.')
                    window = report['present_timing']
                    frames = analyze_mrt_runs.analyze(capture, window['first_present'] + 1, window['last_present'] - 1)
                    (output / 'mrt-run-summary.json').write_text(json.dumps(frames, indent=2), encoding='utf-8')
                    report['mrt_run_samples'] = len(frames)


def write_runtime(output, report):
    dxvk_log = [line for name in LOGS[-2:] for line in live.log_lines(output / name)]
    runtime = gameplay_runtime.evidence(report['runtime'], live.log_lines(output / live.LOG),
                                        live.log_lines(output / 'gx.log'), vulkan_log(output),
                                        dxvk_log, live.log_lines(output / 'server.log'))
    if runtime.get('case') == 'x64-vklayer':
        backend = report.get('backend', {})
        names = {'ContactAO': 'contact_ao', 'ActorAO': 'actor_ao', 'HorizonHaze': 'horizon_haze',
                 'Bloom': 'bloom', 'WorldFog': 'world_fog', 'RegionalFog': 'regional_fog', 'RainFog': 'rain_fog',
                 'FogClouds': 'fog_clouds', 'SkyClouds': 'sky_clouds', 'NightBrightness': 'night_brightness',
                 'LocalLights': 'local_lights', 'CatalogueFog': 'catalogue_fog', 'EquipmentFog': 'equipment_fog',
                 'LocalProbeGI': 'local_probe_gi',
                 'PointShadowRefresh': 'point_shadow_slots', 'WorldComposite': 'world_composite', 'LocalProbeGILamps': 'local_probe_gi_lamps',
                 'StaticSunShadows': 'static_sun_shadows', 'VolumeSunShadows': 'volume_sun_shadows',
                 'FarSunShadows': 'far_sun_shadows', 'DirectionalActorShadows': 'directional_actor_draws',
                 'DirectionalIndirectActorShadows': 'directional_actor_indirect_batches', 'FogDepthFilter': 'fog_depth_filter',
                 'SolarGlare': 'solar_glare', 'LunarGlare': 'lunar_glare',
                 'TideglassUnderwater': 'tideglass_underwater', 'TideglassSurface': 'tideglass_surface',
                 'TideglassReflections': 'tideglass_reflections', 'TideglassStaticMirror': 'tideglass_static_mirror',
                 'TideglassNativeRainSplashes': 'native_rain_splashes',
                 'TideglassRainRings': 'tideglass_rain_rings', 'TideglassShipWakes': 'tideglass_ship_wakes',
                 'TideglassActorMirror': 'tideglass_actor_mirror_draws', 'TideglassMagma': 'tideglass_magma_surface',
                 'Aurora': 'aurora', 'SpellFog': 'spell_fog_medium', 'SpellFogAdditive': 'spell_fog_additive_medium'}
        if backend.get('tideglass_magma_receiver_draws'):
            runtime['tideglass_magma_receiver_draws'] = backend['tideglass_magma_receiver_draws']
        runtime['effects'] = {name: bool(backend.get(key)) for name, key in names.items()}
        runtime['effects']['WeatherLens'] = any(backend.get(key) for key in ('rain_lens', 'snow_lens', 'snow_frost', 'sand_lens'))
        runtime['northlight'] = ('active' if any(runtime['effects'].values())
                                 else 'inactive' if backend.get('layer_loaded') else 'unknown')
        runtime['presentation'] = 'HDR scRGB' if backend.get('hdr_output') else 'SDR'
        if report.get('private_adapter_probe') and backend.get('layer_wsi_present', {}).get('result') == 0:
            runtime['dxvk'] = 'adapter probe only'
    if report.get('case', runtime.get('case')) == 'x64-d3d11' and report.get('backend', {}).get('renderer_active'):
        if report.get('private_adapter_probe') and runtime['dxvk'] == 'active':
            runtime['dxvk'] = 'adapter probe only'
        runtime['northlight'] = 'active'
        runtime['presentation'] = 'HDR scRGB' if 'scRGB presentation active' in report['backend'].get('hdr_output', '') else 'SDR'
        keys = {'AO': 'ContactAO', 'bounce': 'LocalColorBounce', 'bloom': 'Bloom', 'haze': 'HorizonHaze',
                'grade': 'RegionalAppearance', 'staticShadows': 'StaticDirectionalShadows', 'probeGI': 'StaticProbeGI',
                'regionalFog': 'RegionalFog', 'lamps': 'StaticLocalLights', 'actorDraws': 'ActorCasterDraws',
                'materialDraws': 'NativeMaterialRelief', 'pointCubes': 'StaticPointShadows',
                'fineActor': 'FineActorShadows', 'actorCubes': 'AnimatedPointShadows', 'movingProbes': 'MovingActorGI'}
        runtime['effects'] = {keys[name]: int(value) > 0 for name, value in
                              re.findall(r'\b(\w+)=(\d+)\b', report['backend']['world_pass']) if name in keys}
        runtime['effects']['TideglassSurface'] = report['backend'].get('tideglass_surface', False)
        runtime['effects']['TideglassReflections'] = report['backend'].get('water_reflection_samples', 0) > 0
        runtime['effects']['TideglassRainRings'] = report['backend'].get('water_rain_rings', False)
        runtime['effects']['TideglassNativeRainSplashes'] = report['backend'].get('native_rain_splashes', False)
        runtime['effects']['WeatherLens'] = report['backend'].get('weather_lens', False)
        runtime['effects']['TideglassUnderwater'] = report['backend'].get('underwater', False)
        runtime['effects']['SkyDome'] = report['backend'].get('sky_dome', False)
        runtime['effects']['CloudShadows'] = report['backend'].get('cloud_shadows', False)
        runtime['effects']['SkyClouds'] = report['backend'].get('sky_clouds', False)
        runtime['effects']['FogClouds'] = report['backend'].get('fog_banks', False)
        runtime['effects']['LinearHDRHUD'] = report['backend'].get('linear_hdr_hud', False)
        runtime['effects']['EncodedHDRHUD'] = report['backend'].get('encoded_hdr_hud', False)
        runtime['effects']['NativeLocalLights'] = report['backend'].get('native_local_lights', False)
        runtime['effects']['CelestialGlare'] = report['backend'].get('celestial_glare', False)
    report['runtime'] = runtime
    with (output / 'client-runtime.log').open('x', encoding='utf-8') as log:
        for key, value in runtime.items():
            if key not in ('effects', 'quality_settings'):
                print(f'{key}={value if isinstance(value, str) else json.dumps(value)}', file=log)
        for key, value in runtime['effects'].items():
            state = {True: 'enabled', False: 'disabled', None: 'unknown'}.get(value, value)
            print(f'effect.{key}={state}', file=log)


# Shared Quality preset values (src/core/quality_settings.h) for the Lights and Gi evidence gates.
LAYER_LIGHTS_QUALITY = dict(
    LocalLights=1, LocalLightLimit=64, EquipmentLights=1, AttachedLightShadows=0, AttachedShadowInner=40, PointShadows=1,
    PointShadowLimit=64, PointShadowDistance=48, PointShadowRefreshMs=0, PointShadowFacesPerFrame=6,
    PointShadowAdaptiveRefresh=0, ShadowRefreshCpuMs=3)
LAYER_GI_QUALITY = dict(
    GI=1, GIStrength=120, GIRays=64, GIBounces=3, GIFastBVH=1, GIBrightness=0, GIChunkRadius=1, GIDistance=76,
    GIDynamicProbes=1, GIPrelitMix=100, GIPreserveRigidRoomLight=1, GIProbeAhead=0, GIProbeMoveStep=8, GIThreads=1)
SHADOW_EVIDENCE_SCENES = ('ratchet', 'crowd8')


def layer_shadows_requested(args):
    """True when an x64-vklayer capture runs Directional shadows, an accepted family that needs no evidence."""
    return args.case == 'x64-vklayer' and getattr(args, 'effects', None) == 1


def stage_native_shadow_quality(profile_lines):
    """Set the client's own shadow quality to 0. The layer only reads it and draws Northlight shadows while it is 0."""
    kept = [line for line in profile_lines if not re.fullmatch(r'SET extShadowQuality "[^"]*"', line.strip(), re.I)]
    return kept + ['SET extShadowQuality "0"']


EVIDENCE_FAMILIES = ('AoBloom', 'Sky', 'Fog', 'Shadows', 'Lights', 'Gi', 'Materials', 'ScreenWeather', 'Tideglass', 'Hdr', 'Settings')


def evidence_family(value):
    """Validate --evidence-family: 1, none, or a comma-separated list of layer family tokens."""
    text = value.strip()
    if text.lower() in ('1', 'none'):
        return text.lower()
    known = {name.lower(): name for name in EVIDENCE_FAMILIES}
    tokens = [token.strip() for token in text.split(',')]
    unknown = [token for token in tokens if token.lower() not in known]
    if not text or unknown:
        raise argparse.ArgumentTypeError(f"expected 1, none or a list of {', '.join(EVIDENCE_FAMILIES)}; got {unknown or [value]}")
    return ','.join(known[token.lower()] for token in tokens)


def layer_evidence(args):
    """The NORTHLIGHT_VKLAYER_EVIDENCE value for this run, or None when the client starts without the variable."""
    family = getattr(args, 'evidence_family', None) or '1'
    captures = args.case == 'x64-vklayer' and (
        getattr(args, 'effects', None) == 1 or getattr(args, 'stock_spell_fog', None) == 1)
    return family if captures and family != 'none' else None


def layer_environment(env, args):
    # families that are not accepted yet only run with evidence, and Effects=0 still turns everything off
    if evidence := layer_evidence(args):
        env['NORTHLIGHT_VKLAYER_EVIDENCE'] = evidence
    if choice := getattr(args, 'gi_ray_query', None):
        env.update(NORTHLIGHT_VKLAYER_GI_RAY_QUERY=str(int(choice == 'on')), NORTHLIGHT_VKLAYER_GI_MEASURE='1')


def attempt(args, scene):
    output = args.output / args.case / scene
    output.mkdir(parents=True)
    client = output / 'client'
    report = {'status': 'FAIL', 'run_id': uuid.uuid4().hex, 'started': datetime.now(timezone.utc).isoformat(timespec='seconds'),
              'case': args.case, 'scene': scene, 'resolution': args.resolution,
              'camera_route': 'multi-map left-right' if scene == stress_route.SCENE else
                              'left-right' if scene in ROTATING_SCENES else 'stationary',
              'msaa': args.msaa, 'locale': args.locale, 'desktop': args.desktop, 'render_profile_requested': args.render_profile,
              'shadow_stats_requested': getattr(args, 'shadow_stats', False),
              'dxvk_hdr_requested': getattr(args, 'dxvk_hdr', False),
              'require_hdr': getattr(args, 'require_hdr', False),
              'effects_requested': args.effects,
              'horizon_haze_requested': getattr(args, 'horizon_haze', None),
              'spell_visual_kit': getattr(args, 'spell_visual_kit', None),
              'stock_spell_fog_requested': getattr(args, 'stock_spell_fog', None),
              'evidence_family': layer_evidence(args),
              'world_minute': getattr(args, 'world_minute', fixture.WORLD_MINUTE),
              'focus_mode': 'foreground' if args.desktop == 'foreground' else 'background',
              'runtime': {'case': args.case, 'client_executable': CASES[args.case][0], 'client_bits': None}}
    if getattr(args, 'spawn', None) is not None:
        report['spawn'] = list(args.spawn)
    if (spawn_map := getattr(args, 'spawn_map', None)) is not None:
        report['spawn_map'] = {'id': spawn_map[0], 'world': spawn_map[2]}
    try:
        stage(args, scene, client, report)
        measure(args, scene, output, client, report)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        report['error'] = str(error)
    finally:
        for name in LOGS:
            if (client / name).is_file():
                shutil.copyfile(client / name, output / Path(name).name)
        if args.case == 'x64-vklayer' and (client / 'northlight/shot.bmp').is_file():
            shutil.copyfile(client / 'northlight/shot.bmp', output / 'world.bmp')
        if not args.keep_client:
            live.discard_work(report, output, ('client',))
    if getattr(args, 'walk_route', None):
        try:
            write_walk_manifest(args, output, report)
        except (OSError, ValueError) as error:
            report.setdefault('error', str(error))
    if scene == stress_route.SCENE and 'error' in report and 'stress_route' not in report:
        try:
            catalog = output / 'stress-roster.json'
            if catalog.is_file():
                markers = stress_route.phase_markers(live.log_lines(output / 'server.log'), args.stress_laps,
                                                     stress_route.load_catalog(catalog), partial=True)
                if markers:
                    collect_stress(args, output, report, present_log(output, args.case), markers, partial=True)
        except (OSError, ValueError) as error:
            report['stress_analysis_error'] = str(error)
    if 'stress_route' in report and (output / 'water-core.log').is_file():
        report['stress_route']['water_diagnostics'] = stress_route.water_diagnostics(
            live.log_lines(output / 'water-core.log'))
    explore = getattr(args, 'explore', False)
    if explore and 'error' not in report:
        report['status'] = 'EXPLORED'
    elif 'error' not in report:
        try:
            if getattr(args, 'check_device_release', False) or getattr(args, 'm2_capture_audit', False):
                report['device_release'] = device_release_evidence(present_log(output, args.case))
            if getattr(args, 'check_player_shadow', False) and not report.get('player_shadow', {}).get('visible'):
                raise ValueError('Missing Dalaran player shadow contrast. Inspect the 4K screenshot and capture budget.')
            if report['spell_visual_kit'] is not None:
                marker = f"SPELL_VISUAL_SENT kit={report['spell_visual_kit']} actors="
                report['spell_visual_dispatches'] = sum(line.startswith(marker)
                                                         for line in live.log_lines(output / 'server.log'))
                if not report['spell_visual_dispatches']:
                    raise ValueError('The fixture did not send the requested spell visual')
            report['backend'] = backend_evidence(args, output, scene)
            if args.case == 'x64-d3d11':
                scrgb = 'FP16 scRGB presentation active' in report['backend'].get('hdr_output', '')
                fp16 = report['backend'].get('hdr_scene_fp16', False)
                if getattr(args, 'require_hdr', False) and not (scrgb and fp16):
                    raise ValueError('Expected a D3D11 FP16 world and scRGB presentation')
                if getattr(args, 'require_sdr', False) and (scrgb or fp16):
                    raise ValueError('Expected a D3D11 SDR world and presentation')
            if args.case == 'x64-vklayer':
                witness = 1 if getattr(args, 'require_water_reflections', False) else 6 if getattr(args, 'require_static_mirror', False) else 0
                frame = vklayer_world_image(output / 'world.bmp', args.resolution, witness)
                report.setdefault('frame_images', {})['world'] = frame
                if witness == 1:
                    if not report['backend'].get('tideglass_reflections') or not frame['reflection_hit_pixels']:
                        raise ValueError('No confirmed screen-space reflections appeared in the Vulkan hit view')
                    report['backend']['water_reflection_samples'] = frame['reflection_hit_pixels']
                elif witness == 6:
                    if not report['backend'].get('tideglass_static_mirror') or not frame['static_mirror_hit_pixels']:
                        raise ValueError('No offscreen scenery appeared in the Vulkan static mirror hit view')
                    report['backend']['static_mirror_samples'] = frame['static_mirror_hit_pixels']
            if args.case == 'x64-d3d11':
                ticks = report.get('phase_tick_ns', {})
                if args.profile_d3d11_fog:
                    report['d3d11_fog_profile'] = d3d11_fog_profile(
                        live.log_lines(output / 'ReShade.log'), ticks, require_tiles=args.d3d11_fog_tiles)
                measurements = report['backend'].get('fog_history_measurements', ())
                measured = [sample for sample in measurements
                            if ticks.get('start', 0) <= sample['qpc_ns'] <= ticks.get('done', 0)]
                right = ticks.get('right')
                left_pixels = max((item['changed_pixels'] for item in measured if not right or item['qpc_ns'] < right), default=0)
                right_pixels = max((item['changed_pixels'] for item in measured if right and item['qpc_ns'] >= right), default=0)
                report['backend']['fog_history_motion'] = bool(left_pixels and (right_pixels or not right))
                report['backend']['fog_history_motion_pixels'] = {'left': left_pixels, 'right': right_pixels}
            if args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False):
                from d3d11_frame_image import compare_fog_march, verify, verify_menu
                if getattr(args, 'menu_backdrop', None):
                    report['menu'] = verify_menu(output, args.menu_backdrop, getattr(args, 'require_hdr', False))
                report['frame_images'] = verify(output, args.effects != 0)
                if args.d3d11_fog_tiles:
                    report['fog_march_comparison'] = compare_fog_march(output)
            if (scene in ('underwater', 'sewers') and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['underwater']):
                raise ValueError('The underwater fixture did not render the Tideglass underwater pass')
            if (scene == 'sewers' and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['underwater_wmo_cache']):
                raise ValueError('The sewers fixture did not sample a submerged authored WMO liquid cell')
            if (scene == 'ratchet' and args.case == 'x64-vklayer' and getattr(args, 'require_native_rain', False)
                    and not (report['backend'].get('native_rain_splashes') and report['backend'].get('tideglass_rain_rings'))):
                raise ValueError('Ratchet did not render native Tideglass splash rings')
            if (scene == 'harbour' and args.case == 'x64-d3d11' and getattr(args, 'require_native_rain', False)
                    and not (report['backend']['native_rain_splashes'] and report['backend']['water_rain_rings'])):
                raise ValueError('The rainy harbour did not render native Tideglass splash rings')
            if scene=='magma' and args.case=='x64-d3d11' and args.effects!=0 and not report['backend']['magma']:
                raise ValueError('The magma fixture did not render the Tideglass lava surface')
            if (scene == 'felwood' and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['regional_slime_transition_samples']):
                raise ValueError('The Felwood fixture did not render the Tideglass water-to-slime transition')
            if scene == 'aurora' and args.case == 'x64-d3d11' and args.effects != 0:
                if not report['backend']['aurora_emission'] or not report['backend']['aurora_probe_lighting']:
                    raise ValueError('The Icecrown fixture did not render native aurora emission and probe lighting')
            if (scene == 'canopy' and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['tree_canopy']):
                raise ValueError('The Elwynn fixture did not render native tree canopy lighting')
            if (scene == 'quest' and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['quest_marker_samples']):
                raise ValueError('The quest fixture did not restore any visible quest-marker samples')
            if scene == 'quest' and args.case == 'x64-d3d11' and args.effects != 0 and args.capture_frame:
                from d3d11_frame_image import quest_marker_present
                report['frame_images']['quest-marker-gray'] = quest_marker_present(output)
            if args.case == 'x64-d3d11' and getattr(args, 'require_water_reflections', False):
                if not report['backend'].get('water_reflection_samples'):
                    raise ValueError('No reflected scenery samples passed the water mask')
                if args.capture_frame and not report['frame_images'].get('water-reflection', {}).get('colored_pixels'):
                    raise ValueError('The captured water reflection contains no colored scenery')
            required = getattr(args, 'require_d3d11_pass', ())
            missing = [effect for effect in required if not report['backend'].get(effect.replace('-', '_'))]
            if missing:
                raise ValueError(f'The scene did not render the requested D3D11 passes ({", ".join(missing)})')
            if 'terrain-puddles' in required and args.capture_frame:
                puddles = report['frame_images'].get('puddles', {})
                if not puddles.get('changed_raw_pixels') or puddles.get('changed_alpha_pixels'):
                    raise ValueError('The puddle capture must change terrain RGB and preserve its alpha')
            if 'menu-contact' in required and getattr(args, 'capture_frame', False):
                if not report['frame_images'].get('menu-contact', {}).get('changed_pixels'):
                    raise ValueError('The backdrop contact composite did not visibly change the captured menu')
            if 'menu-precipitation' in required and args.capture_frame:
                weather = report['frame_images'].get('menu-precipitation', {})
                if not weather.get('changed_raw_pixels') or weather.get('changed_alpha_pixels'):
                    raise ValueError('The backdrop precipitation must change visible RGB and preserve alpha')
            if 'world-rain-streaks' in required and args.capture_frame:
                if not report['frame_images'].get('rain-streaks', {}).get('changed_raw_pixels'):
                    raise ValueError('The native rain packet must change visible world RGB')
            if 'world-snow' in required and args.capture_frame:
                if not report['frame_images'].get('world-snow', {}).get('changed_raw_pixels'):
                    raise ValueError('The native snow packet must change visible world RGB')
            if 'menu-gi' in required and getattr(args, 'capture_frame', False):
                if not report['frame_images'].get('menu-gi-after', {}).get('changed_pixels'):
                    raise ValueError('The backdrop probe composite did not visibly change the captured menu')
            if ('menu-shadows' in required or 'menu-atmosphere' in required) and getattr(args, 'capture_frame', False):
                lighting = report['frame_images'].get('menu-lighting-after', {})
                if not lighting.get('changed_raw_pixels') or lighting.get('changed_alpha_pixels'):
                    raise ValueError('The backdrop capture has no lighting contribution with preserved alpha')
            if 'menu-point-shadow' in required and getattr(args, 'capture_frame', False):
                points = report['frame_images'].get('menu-point-after', {})
                if not points.get('changed_raw_pixels') or points.get('changed_alpha_pixels'):
                    raise ValueError('The backdrop capture has no visible point shadow with preserved alpha')
            report['status'] = 'PASS'
        except (OSError, ValueError) as error:
            report['error'] = str(error)
    write_runtime(output, report)
    if (args.case == 'stock-x86' and getattr(args, 'backend', None) and report['status'] == 'PASS'
            and (report['runtime']['northlight'] != 'off' or report['runtime']['dxvk'] != 'active')):
        report.update(status='FAIL', error='Expected direct DXVK without Northlight for stock-x86')
    if args.case in tideglass_receipt.CASES and not explore:
        report['receipt'] = tideglass_receipt.build(args, output, report)
        if report['status'] == 'PASS' and (getattr(args, 'shared_settings', None) or getattr(args, 'reflection_distance', None)):
            try:
                tideglass_receipt.validate(report['receipt'])
            except ValueError as error:
                report.update(status='FAIL', error=str(error))
                report['receipt']['status'] = 'FAIL'
    live.write_json(output / 'result.json', report)
    details = [report['error']] if 'error' in report else []
    if args.case.endswith('-dxvk'):
        details.extend(f'{key}={report["runtime"][key]}' for key in ('northlight', 'dxvk'))
    print(f'{report["status"]}: {output / "result.json"}' +
          (' (' + ', '.join(details) + ')' if details else ''), flush=True)
    return report


def check_stress_crowd(timing, max_frame):
    if not timing['effects_enabled']:
        raise ValueError('Dalaran crowd requires Northlight effects throughout the measurement')
    if max_frame is not None and timing['worst_ms'] > max_frame:
        raise ValueError(f"Dalaran crowd exceeded {max_frame:g} ms at {timing['worst_ms']:.3f} ms")


def run_scenes(args):
    reports = [attempt(args, scene) for scene in args.scene]
    if args.scene == [stress_route.SCENE] and args.case == 'x86-native':
        # A fresh process keeps the equipped player workload independent of
        # route memory pressure, creature models and the route's gxFixLag override.
        crowd = argparse.Namespace(**vars(args))
        crowd.scene = ['crowd128']
        crowd.stress_crowd = crowd.present_intervals = True
        crowd.effects = 1
        reports.append(attempt(crowd, 'crowd128'))
    return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--case', choices=CASES, required=True)
    parser.add_argument('--scene', choices=SCENES, nargs='+', default=tuple(
        name for name in SCENES if name not in ('underwater', 'sewers', 'harbour', 'magma', 'undercity', 'aurora', 'canopy', 'felwood',
                                               'quest', 'stormwind', 'throne', 'goldshire_inn', 'grizzly', stress_route.SCENE)))
    parser.add_argument('--spawn', nargs='+', metavar='X,Y,Z,O',
                        help='Override the scene spawn position and facing orientation in radians (X Y Z O or X,Y,Z,O)')
    parser.add_argument('--spawn-map', metavar='MAP',
                        help='Override the scene map (0/Azeroth, 1/Kalimdor, 530/Expansion01/Outland, 571/Northrend); requires --spawn')
    parser.add_argument('--client', type=Path, default=live.fp.client_root(required=False))
    parser.add_argument('--data', type=Path, help='Use MPQs from this Data directory instead of the installed client Data')
    parser.add_argument('--point-transmission-cache', type=Path, help='Use this point-transmission directory for the staged caster tiles and models')
    parser.add_argument('--locale', help='Client locale, such as enUS, when Data holds several (default: the only one)')
    parser.add_argument('--runtime', type=Path, help='Unpacked Northlight runtime or player package')
    parser.add_argument('--backend', type=Path, help='DXVK d3d9.dll matching the client bitness, loaded directly for stock-x86')
    output_mode = parser.add_mutually_exclusive_group()
    output_mode.add_argument('--require-sdr', action='store_true',
                             help='Force SDR and verify output for paired D3D11 or Vulkan layer runs')
    output_mode.add_argument('--require-hdr', action='store_true',
                             help='Request HDR and reject SDR fallback on D3D9, DXVK, D3D11 or the Vulkan layer')
    parser.add_argument('--dxvk-hdr', action='store_true', help='Request HDR and require an FP16 scRGB DXVK swapchain')
    parser.add_argument('--dxvk2', action='store_true', help='Use the DXVK 2 backend rules and verify a 2.x runtime')
    parser.add_argument('--private-adapter-probe', type=Path,
                        help='DXVK d3d9.dll for the stock client legacy adapter probe on an inactive desktop')
    parser.add_argument('--dxvk-adapter', help='Optional DXVK device name filter')
    parser.add_argument('--vulkan-shaders', type=Path, help='Native Vulkan shader set containing manifest.txt')
    parser.add_argument('--graphics', type=Path, default=FIXTURES / 'gameplay-4k.wtf',
                        help='Override the versioned benchmark graphics preset')
    parser.add_argument('--output', type=Path, required=True, help='New output directory')
    parser.add_argument('--resolution', choices=('1280x720', '1920x1080', '2560x1440', '3840x2160'), default='3840x2160',
                        help='Maximized when it equals the primary display, otherwise windowed')
    parser.add_argument('--desktop', choices=('private', 'interactive', 'foreground'),
                        help='Inactive desktop, interactive background, or interactive foreground timing '
                             '(default: private, or foreground with --explore)')
    parser.add_argument('--explore', action='store_true',
                        help='Open one scene to walk around in until you close the game, without measuring it')
    parser.add_argument('--walk-route', type=Path, metavar='JSON',
                        help='With --explore on x64-vklayer, walk the timed route in this file from its own spawn, '
                             'save walk-manifest.json and close the game')
    parser.add_argument('--timeout', type=int, help='Maximum client time per scene (default 180s, one stress lap 240s, two laps 420s)')
    parser.add_argument('--profile-updates', action='store_true', help='Record DX9 geometry and GI update events')
    m2 = parser.add_mutually_exclusive_group()
    parser.add_argument('--profile-m2-packet', choices=('verify', 'rotate', 'submit'),
                        help='Audit or submit opaque models through the native light and normal path')
    m2.add_argument('--profile-crowd-pipeline', choices=('verify', 'run'),
                    help='Audit or run grouped camera queries, early material admission and shared pose bounds together')
    m2.add_argument('--profile-m2-pages', choices=('verify', 'batch', 'rotate'),
                    help='Audit or combine adjacent M2 shadow casters on the private desktop')
    m2.add_argument('--profile-m2-pose', choices=('verify', 'reuse', 'rotate'),
                    help='Audit or reuse M2 pose intervals for shadows on the private desktop')
    m2.add_argument('--profile-m2-admission', choices=('verify', 'skip', 'rotate'),
                    help='Audit or measure early rejection of unavailable normal maps on the private desktop')
    parser.add_argument('--profile-crowd-plan', action='store_true',
                        help='Use worker-planned crowd queries and share current pose bounds on the private desktop')
    parser.add_argument('--profile-crowd-entry', choices=('verify', 'cull'),
                        help='Profile DLL only, isolated x86-native crowd128. Verify real draws or skip hidden camera draws')
    parser.add_argument('--profile-crowd-video', action='store_true',
                        help='Record 310 consecutive half-size BGRA frames for 4K crowd visibility diagnosis')
    parser.add_argument('--disable-crowd-culling', action='store_true',
                        help='Disable automatic camera culling for a matched baseline run')
    parser.add_argument('--profile-crowd-visibility', action='store_true',
                        help='Measure depth rejection and audit early camera queries with a profiling DLL')
    parser.add_argument('--profile-game-scene', action='store_true', help='Request deep GameScene GPU spans')
    parser.add_argument('--dxvk-instancing', action='store_true',
                        help='Enable experimental alpha-tested GameScene and model-normal instancing on Windows DXVK')
    parser.add_argument('--normal-palette', choices=('0', '1', '2'),
                        help='Override deferred normal replay for comparison (0 off, 1 bone rows, 2 include instance rows)')
    parser.add_argument('--profile-mrt-runs', action='store_true',
                        help='Record indexed draw order and successful material MRT bindings (profiling DLL)')
    parser.add_argument('--shader-top', type=int, choices=range(1, 65), metavar='1..64', help='Report the top original DX9 shader pairs')
    parser.add_argument('--shader-pair', metavar='VS:PS', help='Time one pair of 16-digit hexadecimal DX9 hashes')
    parser.add_argument('--shader-pixels', action='store_true', help='Count passing samples on targeted physical draws in a profiling DLL')
    parser.add_argument('--shader-clock', action='store_true',
                        help='Record calibrated GPU and QPC timestamps in the x64 DXVK profiling build')
    parser.add_argument('--shader-material', action='store_true',
                        help='Log material capture outcomes for the selected D3D9 shader pair in a profiling DLL')
    parser.add_argument('--shader-spans', type=int, metavar='1..8192',
                        help='Timestamp budget for a targeted shader pair (default 256)')
    parser.add_argument('--present-intervals', action='store_true',
                        help='Record Northlight CPU Present intervals with diagnostics disabled')
    parser.add_argument('--m2-material-runs', action='store_true',
                        help='Retain compatible M2 pixel material settings in the x64 DXVK proxy')
    parser.add_argument('--m2-sampler-deltas', action='store_true',
                        help='Keep the M2 pixel constant bank through compatible sampler changes on x64 DXVK')
    parser.add_argument('--cache-placement', choices=('shared', 'split', 'replay'),
                        help='Verify large L3 placement for all threads, a split pair, or the replay thread alone')
    parser.add_argument('--cpu-simd', choices=('auto', 'baseline', *X86_SIMD_LEVELS),
                        help='Limit the x86/x64 D3D9 proxy CPU instruction set and verify the startup report')
    parser.add_argument('--engine-mode', choices=('off', 'standard', 'accelerated'),
                        help='Select the startup policy for the 12340 x86 D3D9 proxy')
    parser.add_argument('--check-device-release', action='store_true',
                        help='Require complete DXVK device lifetimes and zero backend references at shutdown')
    parser.add_argument('--check-player-shadow', action='store_true',
                        help='Check underfoot contrast in a post-timing screenshot of the stock 4K Dalaran 512 fixture')
    parser.add_argument('--m2-uploads', choices=('on', 'rotate'),
                        help='Write dynamic buffer bytes to both destinations in one pass on accelerated direct replay')
    parser.add_argument('--m2-capture-audit', action='store_true',
                        help='Compare CPU particle materials and zero-charge index rejections on live accelerated draws')
    parser.add_argument('--m2-engine-mode', choices=('original', 'step-off', 'step-audit', 'heads-audit', 'heads-rotate', 'groups-audit', 'groups-rotate', 'pipeline-audit', 'pipeline-rotate', 'lights-audit', 'lights-rotate', 'optimized'),
                        help='Control x86 engine optimizations or compare particle and lighting work')
    parser.add_argument('--geometry-handoff', choices=('audit', 'rotate'),
                        help='Check or compare dynamic geometry sharing on x86 DXVK with --replay-work batch')
    parser.add_argument('--replay-seconds', choices=(10, 60, 120), default=10, type=int,
                        help='Measure a longer private x86 DXVK window. Ratchet and crowd8 require accelerated defaults.')
    parser.add_argument('--replay-work', choices=('on', 'rotate', 'shaders', 'shader-rotate', 'batch', 'batch-rotate', 'instances', 'instances-rotate', 'direct', 'direct-rotate'),
                        help='Compare buffer uploads, shader lookup, opaque M2 batches, direct state reuse or physical instances on x86 DXVK')
    parser.add_argument('--m2-receiver', choices=('combined', 'rotate', 'audit', 'verify'),
                        help='Prepare the final opaque model shader pair or check it against ordinary submissions')
    parser.add_argument('--m2-producer', choices=('verify', 'rotate'),
                        help='Check pre-DrawBatch model groups or compare them in ABBA order on x86 DXVK')
    parser.add_argument('--draw-packets', choices=('packed', 'rotate'),
                        help='Batch M2 and particle commands on x86 DXVK or compare complete 64-frame ABBA cycles')
    parser.add_argument('--m2-draw-batch', choices=('original', 'packed', 'rotate'),
                        help='Compare ordinary M2 commands with ordered packets and verified alpha-tested instancing')
    parser.add_argument('--m2-material-mode', choices=('off', 'dense', 'rotate'),
                        help='Test M2 material reuse on x86 DXVK with a control, a draw threshold or alternating blocks')
    parser.add_argument('--m2-early-normal-refusal', action='store_true',
                        help='Skip independent normal-map refusals before range capture on x86 DXVK')
    parser.add_argument('--validation', action='store_true',
                        help='Run x64-vklayer with the Khronos validation layer and synchronization validation; '
                             'the log is kept in the output folder')
    parser.add_argument('--gi-ray-query', choices=('on', 'off'),
                        help='Trace x64-vklayer probe GI with Vulkan ray queries or on the CPU, and log its timing. Requires --effects 1')
    parser.add_argument('--shadow-stats', action='store_true',
                        help='Request asynchronous hardware counters for local shadow draws')
    parser.add_argument('--render-profile', action='store_true',
                        help='Enable Northlight per-pass timing for every scene')
    parser.add_argument('--d3d11-direct-composite', action=argparse.BooleanOptionalAction, default=None,
                        help='Override D3D11 MSAA color target reuse. Disable it for the copy-path control run.')
    parser.add_argument('--profile-d3d11-color-chain', action='store_true',
                        help='Measure D3D11 color-chain GPU time and intermediate copies with --no-capture-frame')
    parser.add_argument('--profile-d3d11-fog', action='store_true',
                        help='Measure D3D11 fog march and lamp scattering GPU times with --no-capture-frame')
    parser.add_argument('--d3d11-fog-tiles', action='store_true',
                        help='Enable conservative actor depth tiles for authored D3D11 fog and compare captured passes')
    parser.add_argument('--keep-client', action='store_true', help='Retain private clients for investigation')
    parser.add_argument('--mesh-travel', action='store_true',
                        help='Verify fast D3D11 GI cache publications at two 96-yard fixture moves after timing')
    parser.add_argument('--capture-frame', action=argparse.BooleanOptionalAction, default=None,
                        help='Check D3D11 frames or a screenshot with HUD on x86-native, x64-dxvk or SDR Vulkan. '
                             'Enabled by default for x64-d3d11 and x64-vklayer')
    parser.add_argument('--msaa', type=int, choices=(1, 2, 4, 8), default=1)
    weather_fixture = parser.add_mutually_exclusive_group()
    weather_fixture.add_argument('--rain', action='store_true', help='Run the scene with the heavy rain fixture')
    weather_fixture.add_argument('--snow', action='store_true', help='Run the scene with the heavy snow fixture')
    weather_fixture.add_argument('--sand', action='store_true', help='Run the scene with the sandstorm fixture')
    parser.add_argument('--require-native-rain', action='store_true', help='Require native splash packets and Tideglass rings in the D3D11 harbour or Vulkan Ratchet scene')
    weather_fixture.add_argument('--weather', choices=fixture.WEATHER_STATES, help='Run a heavy weather fixture')
    parser.add_argument('--world-minute', type=int, choices=range(1440), default=fixture.WORLD_MINUTE,
                        metavar='0..1439', help='Frozen world clock, in minutes after midnight')
    parser.add_argument('--menu-weather', action='store_true', help='Verify dwarf-menu snow before the D3D11 world fixture')
    parser.add_argument('--menu-backdrop', choices=('human', 'orc', 'dwarf', 'night-elf'),
                        help='Hold the selected character backdrop before entering the world')
    reflection = parser.add_mutually_exclusive_group()
    reflection.add_argument('--require-water-reflections', action='store_true',
                            help='Require reflected scenery in D3D11 or capture screen-space reflection hits in standalone Vulkan')
    reflection.add_argument('--require-static-mirror', action='store_true',
                            help='Require offscreen static scenery hits in standalone Vulkan')
    parser.add_argument('--water-snapshot', action='store_true',
                        help='Require a standalone Vulkan color and depth snapshot before the first liquid draw')
    parser.add_argument('--require-water-surface', action='store_true',
                        help='Require a standalone Vulkan Tideglass surface composite')
    parser.add_argument('--require-aurora', action='store_true',
                        help='Require the authenticated standalone Vulkan Aurora draw in Icecrown')
    parser.add_argument('--require-d3d11-pass', default=(), nargs='+',
                        choices=('regional-appearance', 'spell-fog', 'spell-fog-banks', 'spell-fog-early', 'hdr-squared-alpha',
                                 'authored-volumetric-fog', 'authored-world-bloom', 'dual-celestial-fog', 'dual-celestial-fog-actors',
                                 'fog-history', 'fog-history-motion', 'fog-froxels', 'water-surface-fog',
                                 'filtered-water-waves', 'terrain-puddles', 'underwater-foam', 'underwater-scenery-reflections',
                                 'underwater-observed-air',
                                 'fog-froxel-reuse', 'fog-froxel-reprojection',
                                 'dual-celestial-surface', 'dual-celestial-actors', 'dual-celestial-actor-detail',
                                 'grass-shadows', 'grass-point-shadows', 'point-transmission-casters', 'moon-floor', 'local-lamp-fog',
                                 'directional-shadow-steps', 'directional-fog-shadow-steps', 'directional-froxel-shadow-steps',
                                 'moving-particle-lights', 'menu-contact', 'menu-gi',
                                 'menu-precipitation', 'supplemental-haze', 'world-rain-streaks', 'world-rain-mist', 'world-snow',
                                 'weather-lens', 'world-sand',
                                 'menu-shadows', 'menu-atmosphere', 'menu-sky', 'menu-point-shadow',
                                 'terrain-shadow-suppressed', 'blob-shadow-attenuated', 'blob-shadow-disabled',
                                 'quest-marker-samples', 'quest-marker-gray-body', 'quest-marker-gray-glow',
                                 'protected-world-names', 'world-name-debug',
                                 'authored-receiver-samples', 'native-receiver-normal-samples', 'material-receiver-normal-samples',
                                 'material-specular-samples', 'material-height-controls'),
                        help='Require live evidence for each selected D3D11 pass')
    parser.add_argument('--effects', type=int, choices=(0, 1),
                        help='Override and verify effects for Northlight D3D9, D3D11 or the stock Vulkan layer')
    parser.add_argument('--shared-settings', type=Path, metavar='DIR',
                        help='Stage northlight-quality.ini, water.ini and the other shared settings files from this directory, '
                             'and require a complete receipt. Use one directory for every backend of a comparison')
    parser.add_argument('--reflection-distance', choices=tuple(tideglass_receipt.DISTANCE_CHOICES),
                        help='Set ReflectionDistance in the staged water.ini and verify it. The legacy choices set only '
                             'ShortReflectionDistance, for Native clients from before Tideglass 0.2.0')
    parser.add_argument('--horizon-haze', type=int, choices=range(101), metavar='0..100',
                        help='Set and verify Horizon Haze strength on either SDR Northlight Vulkan backend')
    parser.add_argument('--spell-visual-kit', type=int, metavar='ID',
                        help='Play the selected installed SpellVisualKit on fixture actors')
    parser.add_argument('--stock-spell-fog', type=int, choices=(0, 1), help='Set the stock Vulkan SpellFog opt-in')
    parser.add_argument('--evidence-family', type=evidence_family, default='1', metavar='1|none|FAMILY[,FAMILY...]',
                        help='NORTHLIGHT_VKLAYER_EVIDENCE for x64-vklayer evidence captures: 1 (every family), none (leave it '
                             'unset, only accepted families run) or a family list (' + ', '.join(EVIDENCE_FAMILIES) + ')')
    parser.add_argument('--westfall-npcs', type=Path, metavar='SCENE.JSON',
                        help='Use the archived Forever Westfall creature layout for x86 DXVK crowd512')
    parser.add_argument('--stress-laps', type=int, choices=(1, 2), default=1,
                        help='Repeat the route with warm renderer and asset caches')
    parser.add_argument('--stress-max-frame-ms', type=float, help='Fail if any checkpoint frame exceeds this budget')
    parser.add_argument('--stress-texture-cache-mib', type=int, choices=range(4097), metavar='0..4096',
                        help='Game texture cache size for the route (x86 default: 128; 0 uses the game default)')
    parser.add_argument('--stress-require-recovery', action='store_true',
                        help='Require GI and shadow recovery, Ratchet water draws on x86 SDR D3D9, and actor casters in crowd128')
    args = parser.parse_args()
    if args.walk_route:
        if not args.explore or args.case != 'x64-vklayer':
            parser.error('--walk-route requires --explore and the x64-vklayer case')
        if args.spawn is not None or args.spawn_map is not None:
            parser.error('--walk-route sets the spawn itself. Remove --spawn and --spawn-map')
        try:
            args.walk_route = load_walk_route(args.walk_route)
        except (OSError, ValueError, TypeError) as error:
            parser.error(f'--walk-route: {error}')
        if list(args.scene) != [args.walk_route['scene']]:
            parser.error(f"--walk-route needs --scene {args.walk_route['scene']}")
        args.spawn, args.spawn_map = args.walk_route['spawn'], args.walk_route['map']
    if args.spawn is not None:
        try:
            args.spawn = fixture.parse_spawn(args.spawn)
        except ValueError as error:
            parser.error(f'--spawn: {error}')
        if len(args.scene) != 1 or args.scene == [stress_route.SCENE]:
            parser.error('--spawn requires exactly one scene other than the stress route')
        if args.westfall_npcs or args.check_player_shadow:
            parser.error('--spawn cannot be combined with --westfall-npcs or --check-player-shadow')
    if args.spawn_map is not None:
        if args.spawn is None:
            parser.error('--spawn-map requires --spawn')
        try:
            args.spawn_map = fixture.parse_spawn_map(args.spawn_map)
        except ValueError as error:
            parser.error(f'--spawn-map: {error}')
    if args.explore:
        if len(args.scene) != 1 or args.scene == [stress_route.SCENE]:
            parser.error('--explore requires exactly one scene other than the stress route')
        if args.desktop not in (None, 'foreground'):
            parser.error('--explore needs a visible foreground window')
        rejected = ['--' + name.replace('_', '-') for name, value in vars(args).items()
                    if name not in EXPLORE_OPTIONS and value != parser.get_default(name)]
        if rejected:
            parser.error('--explore does not measure or capture. Remove ' + ', '.join(rejected))
    if args.desktop is None:
        args.desktop = 'foreground' if args.explore else 'private'
    if args.westfall_npcs:
        dxvk = args.case == 'x86-dxvk' or (args.case == 'stock-x86' and args.backend)
        if (args.scene != ['crowd512'] or not dxvk or args.desktop != 'private'
                or args.check_player_shadow or args.spell_visual_kit is not None):
            parser.error('Westfall NPCs require private x86 DXVK crowd512 without Dalaran shadow checks or spell overrides')
        if not args.westfall_npcs.is_file():
            parser.error('Westfall NPCs require scene.json from forever_m2_fixture.py')
    if args.require_sdr and args.case not in ('x64-vklayer', 'x64-d3d11'):
        parser.error('--require-sdr requires x64-d3d11 or x64-vklayer')
    if args.require_hdr:
        if args.case.endswith('-dxvk'):
            args.dxvk_hdr = True
        elif args.case not in NATIVE_PROXY_CASES and args.case not in ('x64-vklayer', 'x64-d3d11'):
            parser.error('--require-hdr requires a D3D9 proxy, x64-d3d11 or x64-vklayer')
    if args.dxvk_hdr and not args.case.endswith('-dxvk'):
        parser.error('--dxvk-hdr requires x86-dxvk or x64-dxvk')
    if args.dxvk2 and not args.case.endswith('-dxvk'):
        parser.error('--dxvk2 requires x86-dxvk or x64-dxvk')
    if args.timeout is None:
        args.timeout = (420 if args.stress_laps == 2 else 240) if stress_route.SCENE in args.scene else 180
    if stress_route.SCENE in args.scene:
        if args.scene != [stress_route.SCENE] or args.case not in PRESENT_CASES:
            parser.error('Stress route requires its own run with a Northlight renderer')
        if args.capture_frame:
            parser.error('Stress route timing cannot include a frame readback')
        args.capture_frame = False
        if args.effects == 0 or args.weather or args.rain or args.snow or args.sand:
            parser.error('Stress route owns weather changes and requires enabled effects')
    elif args.stress_require_recovery and args.scene == ['crowd128']:
        if args.case not in PRESENT_CASES or args.effects == 0:
            parser.error('Dalaran recovery requires a Northlight renderer with effects enabled')
        if args.stress_laps != 1 or args.stress_texture_cache_mib is not None:
            parser.error('Stress laps and texture cache overrides require --scene stress-route')
        if args.case not in ('native-vulkan', 'native-vulkan-hdr'):
            args.effects = 1
        args.present_intervals = True
    elif (args.stress_laps != 1 or args.stress_max_frame_ms is not None or args.stress_require_recovery or
          args.stress_texture_cache_mib is not None):
        parser.error('Stress flags require --scene stress-route')
    if args.stress_max_frame_ms is not None and (not math.isfinite(args.stress_max_frame_ms) or args.stress_max_frame_ms <= 0):
        parser.error('--stress-max-frame-ms requires a positive finite budget')
    if args.cache_placement and (args.engine_mode != 'accelerated' or args.case not in ('x86-dxvk', 'x86-native')):
        parser.error('--cache-placement requires --engine-mode accelerated on x86-dxvk or x86-native')
    if args.engine_mode and args.case not in ('x86-dxvk', 'x86-native'):
        parser.error('--engine-mode requires the x86 D3D9 proxy')
    if args.private_adapter_probe and (args.case not in ('x64-vklayer', 'x64-d3d11') or args.desktop != 'private'):
        parser.error('--private-adapter-probe requires x64-vklayer or x64-d3d11 on an inactive desktop')
    if args.gi_ray_query and (args.case != 'x64-vklayer' or args.effects != 1):
        parser.error('--gi-ray-query requires x64-vklayer with --effects 1')
    if args.stock_spell_fog is not None and args.case != 'x64-vklayer':
        parser.error('--stock-spell-fog requires x64-vklayer')
    if args.spell_visual_kit is not None and (args.case not in ('x64-vklayer', 'native-vulkan', 'native-vulkan-hdr')
                                             or not 1 <= args.spell_visual_kit <= 0xFFFFFFFF):
        parser.error('--spell-visual-kit requires a Vulkan Northlight case and a positive uint32')
    if (args.shared_settings or args.reflection_distance) and args.case not in tideglass_receipt.CASES:
        parser.error(f'--shared-settings and --reflection-distance require one of {", ".join(tideglass_receipt.CASES)}')
    if args.shared_settings:
        if args.capture_frame is False or stress_route.SCENE in args.scene:
            parser.error('--shared-settings needs captured images and a scene other than the stress route')
        args.capture_frame = True
        args.shared_settings = args.shared_settings.resolve()
        try:
            tideglass_receipt.shared_files(args.shared_settings)
        except ValueError as error:
            parser.error(str(error))
    if args.horizon_haze is not None and (args.case not in ('native-vulkan', 'x64-vklayer') or args.effects is not None):
        parser.error('--horizon-haze requires native-vulkan or x64-vklayer and is independent of --effects')
    if args.shader_pair and not re.fullmatch(r'[0-9a-fA-F]{16}:[0-9a-fA-F]{16}', args.shader_pair):
        parser.error('--shader-pair requires two 16-digit hexadecimal hashes separated by a colon')
    if args.shader_spans is not None:
        if not 1 <= args.shader_spans <= 8192:
            parser.error('--shader-spans must be between 1 and 8192')
        if not args.shader_pair or args.profile_game_scene:
            parser.error('--shader-spans requires --shader-pair in pair-only mode')
    if args.profile_crowd_video:
        if args.resolution != '3840x2160':
            parser.error('--profile-crowd-video requires 3840x2160')
        if not args.profile_crowd_entry and not args.profile_crowd_pipeline and not args.profile_m2_packet:
            args.profile_crowd_visibility = True
    if args.profile_m2_admission or args.profile_m2_pose or args.profile_m2_pages or args.profile_crowd_pipeline or args.profile_m2_packet:
        if (args.case != 'x86-native' or args.desktop != 'private' or args.scene != ['crowd128'] or
                args.resolution != '3840x2160' or args.effects != 1 or args.render_profile or
                args.profile_crowd_entry or args.profile_crowd_visibility or args.shader_pixels):
            flag = '--profile-m2-admission' if args.profile_m2_admission else '--profile-m2-pose'
            if args.profile_m2_pages:
                flag = '--profile-m2-pages'
            if args.profile_crowd_pipeline:
                flag = '--profile-crowd-pipeline'
            elif args.profile_m2_packet:
                flag = '--profile-m2-packet'
            parser.error(flag + ' requires a private 4K x86-native crowd128 run with --effects 1')
        args.present_intervals = True
    if args.profile_m2_packet and (
            args.profile_m2_admission or args.profile_m2_pose or args.profile_m2_pages or
            (args.profile_crowd_pipeline and (args.profile_crowd_pipeline, args.profile_m2_packet)
             not in (('verify', 'verify'), ('run', 'submit')))):
        parser.error('--profile-m2-packet requires an isolated trial or matching crowd pipeline mode')
    if args.profile_crowd_pipeline:
        verify = args.profile_crowd_pipeline == 'verify'
        args.profile_crowd_entry = 'verify' if verify else 'cull'
        args.profile_crowd_plan = True
        args.profile_m2_admission = 'verify' if verify else 'skip'
        args.profile_m2_pose = 'verify' if verify else 'reuse'
    elif args.profile_crowd_video and args.profile_m2_packet:
        # The recorder needs the dense draw count. Verify keeps all camera
        # draws, including on both sides of a packet mode transition.
        args.profile_crowd_entry = 'verify'
    if args.profile_crowd_plan and (not args.profile_crowd_entry or args.desktop != 'private'):
        parser.error('--profile-crowd-plan requires --profile-crowd-entry on the private desktop')
    if args.profile_crowd_entry:
        if (args.case != 'x86-native' or args.scene != ['crowd128'] or args.profile_crowd_visibility or
                args.resolution != '3840x2160' or args.effects != 1 or args.render_profile or args.shader_pixels):
            parser.error('--profile-crowd-entry requires isolated 3840x2160 x86-native crowd128 with --effects 1')
        args.present_intervals = True
    if args.profile_crowd_visibility:
        if args.case != 'x86-native' or args.scene != ['crowd128'] or args.shader_pixels:
            parser.error('--profile-crowd-visibility requires x86-native crowd128 without --shader-pixels')
        args.present_intervals = True
    if args.shader_pixels and (not args.shader_pair or args.profile_game_scene):
        parser.error('--shader-pixels requires --shader-pair in pair-only mode')
    if args.shader_clock and (not args.shader_pair or args.profile_game_scene or args.case != 'x64-dxvk'):
        parser.error('--shader-clock requires a targeted shader pair on x64 DXVK')
    if args.shader_material and (not args.shader_pair or args.profile_game_scene):
        parser.error('--shader-material requires --shader-pair in pair-only mode')
    if args.profile_mrt_runs and (not args.render_profile or not (
            args.case in ('x86-dxvk', 'x64-dxvk') or (args.case == 'x86-native' and args.desktop == 'private'))):
        parser.error('--profile-mrt-runs requires --render-profile on DXVK or private x86-native')
    if (args.profile_updates or args.profile_game_scene or args.shader_top or args.shader_pair or
            args.dxvk_instancing or args.normal_palette) and (
            not args.render_profile or args.case not in ('x86-dxvk', 'x64-dxvk')):
        parser.error('DX9 shader and update probes require --render-profile on an x86-dxvk or x64-dxvk case')
    if args.require_native_rain:
        required_scene = {'x64-d3d11': 'harbour', 'x64-vklayer': 'ratchet'}.get(args.case)
        if not required_scene or required_scene not in args.scene or not args.rain or args.effects == 0:
            parser.error('--require-native-rain requires --rain and enabled effects in x64-d3d11 harbour or x64-vklayer ratchet')
    if args.menu_weather and args.case not in ('x64-d3d11', 'x64-vklayer'):
        parser.error('--menu-weather requires the x64-d3d11 or x64-vklayer case')
    if args.menu_backdrop and args.case not in ('x64-d3d11', 'x64-vklayer', 'x64-dxvk'):
        parser.error('--menu-backdrop requires the x64-d3d11, x64-vklayer or x64-dxvk case')
    if args.menu_weather and args.menu_backdrop not in (None, 'dwarf'):
        parser.error('--menu-weather uses the dwarf backdrop')
    if args.require_water_reflections and (args.case not in ('x64-d3d11', 'x64-vklayer') or args.effects == 0):
        parser.error('--require-water-reflections requires x64-d3d11 or x64-vklayer with effects enabled')
    if args.require_static_mirror and (args.case != 'x64-vklayer' or args.effects == 0):
        parser.error('--require-static-mirror requires x64-vklayer with effects enabled')
    if args.water_snapshot and (args.case != 'x64-vklayer' or args.effects == 0):
        parser.error('--water-snapshot requires the x64-vklayer case with effects enabled')
    if args.require_water_surface and (args.case != 'x64-vklayer' or args.effects == 0):
        parser.error('--require-water-surface requires the x64-vklayer case with effects enabled')
    if args.require_aurora and (args.case != 'x64-vklayer' or args.scene != ['aurora'] or args.effects == 0):
        parser.error('--require-aurora requires the x64-vklayer aurora scene with effects enabled')
    if args.require_d3d11_pass and (args.case != 'x64-d3d11' or args.effects == 0):
        parser.error('--require-d3d11-pass requires the x64-d3d11 add-on with effects enabled')
    if args.mesh_travel and (args.case != 'x64-d3d11' or args.effects == 0 or set(args.scene) - {'crowd8', 'ratchet'}):
        parser.error('--mesh-travel requires enabled x64-d3d11 effects in the crowd8 or ratchet scene')
    if args.present_intervals and args.case not in PRESENT_CASES:
        parser.error('--present-intervals requires a Northlight renderer')
    if args.explore:
        args.capture_frame = False
    if args.capture_frame is None:
        args.capture_frame = args.case in ('x64-d3d11', 'x64-vklayer')
    if (args.d3d11_direct_composite is not None or args.profile_d3d11_color_chain) and (
            args.case != 'x64-d3d11' or args.effects == 0):
        parser.error('D3D11 color-chain options require x64-d3d11 with enabled effects')
    if args.profile_d3d11_color_chain and args.capture_frame:
        parser.error('--profile-d3d11-color-chain requires --no-capture-frame')
    if args.profile_d3d11_fog and (args.case != 'x64-d3d11' or args.capture_frame or args.effects == 0):
        parser.error('--profile-d3d11-fog requires x64-d3d11 with enabled effects and --no-capture-frame')
    if args.d3d11_fog_tiles and (args.case != 'x64-d3d11' or args.effects == 0):
        parser.error('--d3d11-fog-tiles requires x64-d3d11 with enabled effects')
    if args.check_device_release and (args.case != 'x86-dxvk' or args.desktop != 'private'):
        parser.error('--check-device-release requires the private x86 DXVK client')
    if args.check_player_shadow:
        if (args.scene != ['crowd512'] or args.case != 'x86-dxvk' or args.desktop != 'private'
                or args.resolution != '3840x2160' or args.effects != 1 or args.world_minute != fixture.WORLD_MINUTE
                or args.rain or args.snow or args.sand or args.weather):
            parser.error('Player shadow check requires private x86 DXVK, 4K crowd512, effects on and standard time and weather')
        args.capture_frame = True
    if args.capture_frame and args.case not in (*GAME_SCREENSHOT_CASES, 'x64-d3d11'):
        parser.error('--capture-frame requires the x64-d3d11 add-on, x86-native, x86-dxvk, x64-dxvk or an SDR Vulkan case')
    if args.cpu_simd and args.case not in PROXY_CASES:
        parser.error('--cpu-simd requires a Northlight D3D9 proxy')
    if args.m2_engine_mode in ('heads-audit', 'heads-rotate') and (
            args.m2_receiver not in (None, 'combined') or args.m2_draw_batch or args.m2_material_mode or args.render_profile):
        parser.error('Use a fixed release renderer path when comparing particle geometry')
    if args.m2_receiver and (args.m2_draw_batch or args.m2_material_mode or args.render_profile):
        parser.error('Measure M2 receiver preparation separately in the release build')
    if args.replay_seconds != 10 and not args.replay_work:
        if (args.engine_mode != 'accelerated' or args.m2_engine_mode or args.m2_receiver or args.m2_draw_batch
                or args.m2_material_mode or args.render_profile):
            parser.error('An extended window requires accelerated defaults or --replay-work')
    allowed_receivers = (None, 'combined')
    if args.replay_work in ('batch', 'batch-rotate', 'instances', 'instances-rotate', 'direct', 'direct-rotate'):
        allowed_receivers = ('combined',)
        if args.replay_work in ('batch', 'instances', 'direct'):
            allowed_receivers += ('verify',)
        elif args.replay_work == 'direct-rotate':
            # Toggle the entire opaque model path in the same 16-frame
            # halves. Use combined to measure only the last optimization.
            allowed_receivers += ('rotate',)
        if not args.m2_receiver:
            args.m2_receiver = 'combined'
    if args.geometry_handoff and (args.m2_engine_mode != 'optimized' or args.replay_work != 'batch'
                                  or args.m2_receiver != 'combined'):
        parser.error('Use --geometry-handoff with --m2-engine-mode optimized --replay-work batch and the combined receiver')
    group_trial = args.m2_engine_mode in ('groups-audit', 'groups-rotate')
    if group_trial and (args.replay_work != 'batch' or args.m2_receiver != 'combined'):
        parser.error('Emitter groups require --replay-work batch and the combined receiver')
    pipeline_trial = args.m2_engine_mode in ('pipeline-audit', 'pipeline-rotate')
    combined_audit = (args.m2_engine_mode == 'pipeline-audit' and args.m2_producer == 'verify'
                      and args.draw_packets == 'packed' and args.replay_work == 'instances' and args.m2_receiver == 'verify')
    direct_capture = args.replay_work == 'direct' and args.m2_receiver == 'combined'
    if args.m2_uploads and (not direct_capture or args.engine_mode != 'accelerated'
                            or (args.m2_uploads == 'rotate' and (args.replay_seconds < 60 or args.m2_engine_mode
                                                                or args.m2_producer or args.draw_packets or args.m2_capture_audit))):
        parser.error('Fused uploads require accelerated direct replay. Rotate alone for at least 60 seconds.')
    if (pipeline_trial or args.m2_capture_audit) and (args.engine_mode != 'accelerated' or not (direct_capture or combined_audit)):
        parser.error('Capture checks require accelerated direct replay with combined receivers or a verified pipeline and packed instances')
    light_trial = args.m2_engine_mode in ('lights-audit', 'lights-rotate')
    if light_trial and (args.replay_work != 'batch' or args.m2_receiver != 'combined'):
        parser.error('Parallel lights require --replay-work batch and the combined receiver')
    if args.replay_work and ((not group_trial and not pipeline_trial and not light_trial and args.m2_engine_mode not in (None, 'optimized')) or args.m2_receiver not in allowed_receivers
                              or args.m2_draw_batch or args.m2_material_mode or args.render_profile):
        parser.error('Replay work requires a fixed release renderer and engine mode')
    packet_instances = bool(args.draw_packets and args.replay_work == 'instances')
    if args.draw_packets and args.m2_producer and (not packet_instances or
            (args.draw_packets == 'rotate') != (args.m2_producer == 'rotate')):
        parser.error('Joint producer and packet runs require physical instances and matching rotation modes')
    if args.draw_packets and (args.engine_mode != 'accelerated' or args.replay_work not in ('direct', 'instances')
                              or (args.draw_packets == 'rotate' and (args.replay_seconds < 60 or args.m2_receiver != 'combined'))):
        parser.error('Draw packets require accelerated direct or instanced replay. Rotation needs combined receivers and at least 60 seconds.')
    if args.m2_producer:
        receiver = 'verify' if args.m2_producer == 'verify' else 'combined'
        if (args.engine_mode != 'accelerated' or (args.replay_work != 'direct' and not packet_instances) or args.m2_receiver != receiver
                or (args.m2_producer == 'rotate' and args.replay_seconds < 60)):
            parser.error(f'M2 producer requires accelerated direct replay or packed instances with --m2-receiver {receiver}'
                         ' and at least 60 seconds for rotation')
    m2_comparison = (args.m2_material_mode or args.m2_engine_mode or args.m2_draw_batch
                     or args.m2_receiver or args.replay_work)
    if m2_comparison or args.replay_seconds != 10:
        # Keep replay experiments on their original dense rosters. A longer
        # default-path run only changes the duration of the fixture camera.
        scenes = ('crowd128', 'crowd512') if m2_comparison else ('crowd8', 'crowd128', 'crowd512', 'ratchet')
        if (args.case != 'x86-dxvk' or args.desktop != 'private' or args.effects != 1
                or not args.scene or any(name not in scenes for name in args.scene)):
            if m2_comparison:
                parser.error('M2 comparisons require private x86 DXVK crowd scenes with --effects 1')
            parser.error('Extended windows require private x86 DXVK crowd scenes or Ratchet with --effects 1')
        args.present_intervals = True
    if args.m2_material_runs and args.case!='x64-dxvk':
        parser.error('--m2-material-runs requires --case x64-dxvk')
    if args.m2_sampler_deltas and args.case!='x64-dxvk':
        parser.error('--m2-sampler-deltas requires --case x64-dxvk')
    if args.m2_early_normal_refusal and args.case!='x86-dxvk':
        parser.error('--m2-early-normal-refusal requires --case x86-dxvk')
    if args.validation and args.case != 'x64-vklayer':
        parser.error('--validation requires the x64-vklayer case')
    if args.render_profile and args.case not in NORTHLIGHT_D3D9_CASES and args.case not in ('native-vulkan', 'native-vulkan-hdr', 'x64-vklayer'):
        parser.error('--render-profile requires a Northlight case')
    if args.effects is not None and args.case not in (*NORTHLIGHT_D3D9_CASES, 'x64-d3d11', 'x64-vklayer'):
        parser.error('--effects requires a Northlight D3D9, D3D11 or x64-vklayer case')
    if os.name != 'nt':
        parser.error('Live gameplay timing requires a Windows GPU and desktop session')
    stock_vulkan = args.case in ('stock-vulkan', 'x64-vklayer')
    if not args.client or not (live.fp.is_client(args.client) or
                               stock_vulkan and (args.client / 'WowClient64.exe').is_file()):
        parser.error('Set NORTHLIGHT_CLIENT or pass --client with a 3.3.5a client directory')
    if not args.case.startswith('stock-') and (not args.runtime or not args.runtime.is_dir()):
        parser.error('Northlight cases require --runtime')
    if args.case == 'stock-x86' and args.backend and not args.backend.is_file():
        parser.error('Direct DXVK requires a 32-bit d3d9.dll file')
    if args.case.endswith('-dxvk') and (not args.backend or not args.backend.is_file()):
        parser.error('DXVK cases require --backend')
    if CASES[args.case][1] == '-vulkan':
        game_directory = args.client if stock_vulkan else args.runtime
        args.vulkan_shaders = (args.vulkan_shaders or game_directory / 'VulkanShaders').resolve()
        if not (args.vulkan_shaders / 'manifest.txt').is_file():
            parser.error('Pass --vulkan-shaders with a client-compatible shader set containing manifest.txt')
    try:
        display = primary_display_pixels()
    except ValueError as error:
        parser.error(str(error))
    requested = tuple(map(int, args.resolution.split('x')))
    if requested[0] > display[0] or requested[1] > display[1]:
        parser.error(f'--resolution {args.resolution} exceeds the {display[0]}x{display[1]} primary display')
    args.maximize = requested == display
    if args.timeout < 45 or len(set(args.scene)) != len(args.scene):
        parser.error('Use distinct scenes and a timeout of at least 45 seconds')
    args.output = args.output.resolve()
    args.client = args.client.resolve()
    args.data = (args.data or args.client / 'Data').resolve()
    try:
        args.locale = live.data_locale(args.data, args.locale)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    for source in (args.client, args.data, args.runtime, args.vulkan_shaders, args.shared_settings):
        if source and (args.output.is_relative_to(source.resolve()) or source.resolve().is_relative_to(args.output)):
            parser.error('Benchmark output must be disjoint from client, runtime, shader and settings inputs')
    args.output.mkdir(parents=True, exist_ok=False)
    reports = run_scenes(args)
    expected = 'EXPLORED' if args.explore else 'PASS'
    passed = all(report['status'] == expected for report in reports)
    live.write_json(args.output / 'summary.json', {'status': expected if passed else 'FAIL', 'runs': reports})
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
