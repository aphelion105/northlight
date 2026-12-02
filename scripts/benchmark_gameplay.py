"""Measure the same live Dalaran, Ratchet and Valgarde workloads on Windows backends."""

import argparse
from contextlib import ExitStack
import csv
import ctypes
from ctypes import wintypes
import json
import math
import os
from pathlib import Path
import re
import shutil
from statistics import mean
import struct
import subprocess
import sys
import time

import run_northrend_baseline as live
import northrend_fixture_server as fixture
import gameplay_runtime
import client_archives
from package_vulkan_layer import PACKAGE_FILES as VKLAYER_FILES

SCENES = {
    'crowd8': ('crowd', fixture.SMALL_BENCHMARK_CROWD),
    'crowd128': ('crowd', fixture.DEFAULT_CROWD_SIZE),
    'crowd512': ('m2-stress', fixture.M2_STRESS_SIZE),
    'ratchet': (fixture.RATCHET_PAN, fixture.RATCHET_CROWD_SIZE),
    'valgarde': (fixture.VALGARDE, fixture.VALGARDE_CROWD_SIZE),
    'underwater': (fixture.SUBMERGED, fixture.SMALL_BENCHMARK_CROWD),
    'harbour': (fixture.HARBOUR, fixture.SMALL_BENCHMARK_CROWD),
    'magma': (fixture.MAGMA, fixture.SMALL_BENCHMARK_CROWD),
    'aurora': (fixture.AURORA, fixture.SMALL_BENCHMARK_CROWD),
}
ROTATING_SCENES = frozenset({'ratchet', 'valgarde'})
CASES = {
    'stock-x86': ('Wow.exe', '', 'GxWindowClassD3d'),
    'stock-x64': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'stock-d3d11': ('WowClient64.exe', '-d3d11', 'GxWindowClassD3d11'),
    'x64-d3d11': ('WowClient64.exe', '-d3d11', 'GxWindowClassD3d11'),
    'stock-vulkan': ('WowClient64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'x64-vklayer': ('WowClient64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'x86-dxvk': ('Wow.exe', '', 'GxWindowClassD3d'),
    'x64-dxvk': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'native-d3d9ex': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-d3d9ex-hdr': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-vulkan': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'native-vulkan-hdr': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
}
NORTHLIGHT_D3D9_CASES = frozenset({'x86-dxvk', 'x64-dxvk', 'native-d3d9ex', 'native-d3d9ex-hdr'})
VULKAN_SDR_CASES = frozenset({'stock-vulkan', 'x64-vklayer', 'native-vulkan'})
ADDON = 'NorthlightGameplayBenchmark'
FIXTURES = Path(__file__).with_name('fixtures') / 'gameplay-benchmark'
RUNTIME_FILES = ('northlight-assets.bin', 'northlight-quality.ini', 'celestial-profiles.ini',
                 'shadow-range-profiles.ini', 'water-core.dll', 'water.ini', 'water-host.ini')
LOGS = (live.LOG, 'water-core.log', 'Logs/gx.log', 'Logs/d3d11.log', 'ReShade.log', 'Logs/vulkan.log', 'Logs/wow_client.log', 'Logs/GlueXML.log', 'Logs/Extensions.log',
        'Logs/DevLua.log', 'northlight/northlight-vklayer.log', 'Wow_d3d9.log', 'WowClient64_d3d9.log')


def stats(frames, elapsed_ms):
    slowest = sorted(frames, reverse=True)[:math.ceil(len(frames) / 1000)]
    return {'avg_fps': len(frames) * 1000 / elapsed_ms, 'low_0_1_fps': 1000 / mean(slowest),
            'low_sample_count': len(slowest), 'frames': len(frames), 'window_seconds': elapsed_ms / 1000,
            'worst_ms': slowest[0]}


def read_timing(events, scene):
    fixture_scene, count = SCENES[scene]
    roster = fixture.scene_roster(fixture_scene, count)
    spawn = fixture.spawn_record(roster, b''.join(fixture.crowd_packets(roster)))
    arm = f'BENCH_ARM actors={count}'
    if events.count(spawn) != 1 or events.count(arm) != 1 or events.index(spawn) >= events.index(arm):
        raise ValueError('The loopback server did not arm the expected equipped roster')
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
        raise ValueError('Invalid timing markers for the ten-second window')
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
    if (not frames or len(frames) != expected or min(frames) <= 0 or elapsed < 9999 or
            elapsed - frames[-1] > 10000.001 or abs(elapsed - sum(frames)) > 5):
        raise ValueError('Frame count or elapsed time differs from the timing payload')
    if abs((ticks['done'] - ticks['start']) / 1e6 - elapsed) > 600:
        raise ValueError('Invalid timing markers for the ten-second window')
    report = {'roster_sha256': spawn.rsplit('=', 1)[1], 'actors_queried': count,
              'phase_tick_ns': ticks, 'timing': stats(frames, elapsed)}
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


def stage(args, scene, client, report):
    game, launch_flag, _ = CASES[args.case]
    haze_strength = getattr(args, 'horizon_haze', None)
    stock = args.case.startswith('stock-') or args.case in ('x64-d3d11', 'x64-vklayer')
    proxy = args.case.endswith('-dxvk')
    native = args.case.startswith('native-')
    runtime = args.runtime
    moon_art = Path('world-cache/celestial/moon.fct')
    base_game = game if not native else 'Wow.exe'
    scene_id, _ = SCENES[scene]
    world = fixture.map_for(scene_id)[2]
    tiles = live.RATCHET_TILES if scene in ('ratchet', 'underwater', 'harbour') else None
    if scene == 'magma':
        tiles = {f'{x}_{y}' for x in range(30,37) for y in range(43,50)}
    anchor = {fixture.VALGARDE: fixture.VALGARDE_TILE, fixture.AURORA: fixture.AURORA_TILE}.get(scene_id)
    if anchor:
        # Three neighboring tiles in each direction cover the preset's far clip.
        x, y = map(int, anchor.split('_'))
        tiles = {f'{tx}_{ty}' for tx in range(x - 3, x + 4) for ty in range(y - 3, y + 4)}
    files = {}
    uses_cache = not stock or args.case in ('x64-d3d11', 'x64-vklayer')
    cache_world = world if uses_cache else None
    for relative in live.copies(args.client, cache_world, base_game, tiles, data=args.data):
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
    if not stock:
        if anchor and Path(f'world-cache/{world}/{anchor}.fg3') not in files:
            raise ValueError(f'Missing the {scene} static geometry tile')
        if not any(path.parts[:2] == ('world-cache', world) and path.suffix == '.fg3' for path in files):
            raise ValueError(f'The benchmark needs the installed {world} static geometry cache')
        for name in (*RUNTIME_FILES, game if native else 'd3d9.dll'):
            path = runtime / name
            if path.is_file() or name in ('northlight-assets.bin', 'd3d9.dll', game):
                files[Path(name)] = path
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
        for name in ('northlight-renderer.ini', 'northlight-materials-d3d11.bin', 'northlight-liquids-d3d11.bin', 'northlight-emission.bin'):
            if (runtime / name).is_file():
                files[Path(name)] = runtime / name
    if args.case == 'x64-vklayer':
        for relative in VKLAYER_FILES:
            files[relative] = runtime / relative
        quality = Path('northlight-quality.ini')
        if (runtime / quality).is_file():
            files[quality] = runtime / quality
        for name in ('forever-atmosphere.bin', 'northlight-liquids-d3d11.bin', 'water.ini', 'northlight/aurora-mask.blp',
                     moon_art):
            path = Path(name)
            source = next((base / path for base in (runtime, args.client) if (base / path).is_file()), None)
            if source:
                files[path] = source
    if proxy:
        files[Path('backend_d3d9.dll')] = args.backend
    if private_adapter := getattr(args, 'private_adapter_probe', None):
        files[Path('d3d9.dll')] = private_adapter
        report['private_adapter_probe'] = private_adapter.name
    if args.case == 'native-vulkan' and haze_strength is not None:
        # Imported atmosphere takes precedence over the standalone haze pass.
        files.pop(Path('forever-atmosphere.bin'), None)
    if Path(game) not in files:
        raise ValueError(f'Missing {game} in the input client')
    pe_client = 'Wow.exe' if game == 'Wow.exe' else 'WowClient64.exe'
    live.stage_pe(files[Path(game)], pe_client)
    report['runtime']['client_bits'] = 32 if pe_client == 'Wow.exe' else 64
    for name in ('d3d9.dll', 'backend_d3d9.dll', 'version.dll', 'northlight/VkLayer_northlight.dll'):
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

    if args.case == 'x64-vklayer' and getattr(args, 'effects', None) is not None:
        profile = client / 'northlight' / 'ao.ini'
        static_mirror = int(bool(args.effects and getattr(args, 'require_static_mirror', False)))
        text = re.sub(r'(?m)^[ \t]*(?:strength|haze|bloom|nightbrightness|worldfog|regionalfog|fogclouds|skyclouds|tideglassunderwater|tideglasssurface|tideglassreflections|staticmirror|aurora|rainlens|snowlens|snowfrost|sandlens|debug|hide)[ \t]*=[^\r\n]*', '',
                      profile.read_text(encoding='utf-8-sig'))
        if args.effects == 0:
            extra = dict.fromkeys(('cataloguelamps', 'cataloguefog', 'cataloguepointshadows', 'probegi',
                                   'staticshadows', 'actorshadows', 'celestialeffects', 'tideglasswakes',
                                   'tideglassactormirror', 'tideglassmagma', 'tideglassmagmashade',
                                   'tideglassmagmaglow', 'tideglassmagmabracket', 'equipmentfog', 'wmocavity'), '0')
            extra['terrainweather'] = 'none'
            text = re.sub(rf'(?im)^[ \t]*(?:{"|".join(extra)})[ \t]*=[^\r\n]*', '', text).rstrip()
            text += '\n' + '\n'.join(f'{key} = {value}' for key, value in extra.items()) + '\n'
        profile.write_text(text.rstrip() + f'\nstrength = {100 * args.effects}\nhaze = {50 * args.effects}\n'
                           f'bloom = {args.effects}\nworldfog = {args.effects}\nregionalfog = {args.effects}\n'
                           f'nightbrightness = {50 * args.effects}\nfogclouds = {args.effects}\nskyclouds = {args.effects}\n'
                           f'tideglassunderwater = {args.effects}\ntideglasssurface = {args.effects}\n'
                           f'tideglassreflections = {args.effects}\nstaticmirror = {static_mirror}\n'
                           f'aurora = {100 * args.effects}\nrainlens = {args.effects}\n'
                           f'snowlens = {args.effects}\nsnowfrost = {args.effects}\nsandlens = {args.effects}\ndebug = 0\nhide = none\n',
                           encoding='utf-8')
        inputs['northlight/ao.ini'] = live.digest(profile)
    quality_file = Path('northlight-quality.ini')
    shared_layer_haze = args.case == 'x64-vklayer' and haze_strength is not None and quality_file in files
    if args.case == 'x64-vklayer' and haze_strength is not None and not shared_layer_haze:
        profile = client / 'northlight' / 'ao.ini'
        text = re.sub(r'(?im)^[ \t]*haze[ \t]*=[^\r\n]*(?:\r?\n|$)', '',
                      profile.read_text(encoding='utf-8-sig'))
        profile.write_text(text.rstrip() + f'\nhaze = {haze_strength}\n', encoding='utf-8')
        inputs['northlight/ao.ini'] = live.digest(profile)

    if (client / 'water-core.dll').is_file():
        archive_list = client / 'northlight-water-archives.txt'
        archives = client_archives.chain(client, locale='enGB')
        archive_list.write_text(''.join(f'./{path.relative_to(client).as_posix()}\n' for path in archives), encoding='utf-8')
        inputs[archive_list.name] = live.digest(archive_list)
    if args.case == 'x64-d3d11':
        reshade = client / 'ReShade.ini'
        reshade.write_text('[OVERLAY]\nLanguage=en-US\nTutorialProgress=4\n', encoding='ascii')
        inputs[reshade.name] = live.digest(reshade)

    if not stock:
        config = '[Renderer]\nHDRPipelineVersion=2\nSettingsOverlay=0\n'
        config += f'ExperimentalHDR={int(args.case.endswith("-hdr"))}\n'
        if proxy:
            config += 'Backend=dxvk\nBackendPath=backend_d3d9.dll\n'
            (client / 'dxvk.conf').write_text('d3d9.presentInterval = 0\ndxvk.allowFse = False\n'
                                             'd3d9.enumerateByDisplays = False\n', encoding='ascii')
            inputs['dxvk.conf'] = live.digest(client / 'dxvk.conf')
        renderer = client / 'northlight-renderer.ini'
        renderer.write_text(config, encoding='ascii')
        inputs[renderer.name] = live.digest(renderer)
    shared_layer_off = args.case == 'x64-vklayer' and getattr(args, 'effects', None) == 0 and quality_file in files
    if not stock or shared_layer_haze or shared_layer_off or (args.case == 'x64-d3d11' and getattr(args, 'effects', None) is not None):
        quality = client / quality_file
        template = quality if quality.is_file() else live.fp.RENDERER / 'windows-package' / quality.name
        profile = template.read_text(encoding='utf-8-sig')
        settings = {} if shared_layer_haze or shared_layer_off else {
            'CommandStream': int(proxy or launch_flag == '-vulkan'), 'StreamFrameSkip': 0, 'RenderProfile': int(args.render_profile)}
        if getattr(args, 'effects', None) is not None:
            settings['Effects'] = args.effects
        if haze_strength is not None and (args.case == 'native-vulkan' or shared_layer_haze):
            settings.update(WorldFog=1, HorizonHaze=haze_strength)
        if not (shared_layer_haze or shared_layer_off) and args.render_profile:
            settings.update(Diagnostics=1, DiagReplayProbe=0)
        for key in settings:
            profile = re.sub(rf'(?im)^[;#]?[ \t]*{key}[ \t]*=[^\r\n]*(?:\r?\n|$)', '', profile)
        profile, count = re.subn(r'(?im)^\[Quality\][ \t]*$',
                                 '[Quality]\n' + '\n'.join(f'{key}={value}' for key, value in settings.items()), profile)
        if count != 1:
            raise ValueError('The renderer quality profile needs one [Quality] section')
        quality.write_text(profile, encoding='utf-8')
        inputs[quality.name] = live.digest(quality)
    addon = client / 'Interface' / 'AddOns' / ADDON
    addon.mkdir(parents=True)
    for suffix in ('toc', 'lua'):
        path = addon / f'{ADDON}.{suffix}'
        shutil.copyfile(FIXTURES / path.name, path)
        inputs[path.name] = live.digest(path)
    screenshot = args.case in VULKAN_SDR_CASES and getattr(args, 'capture_frame', False)
    scene_config = addon / 'Scene.lua'
    scene_config.write_text(f'NorthlightBenchmarkRotate = {str(scene in ROTATING_SCENES).lower()}\n'
                            f'NorthlightBenchmarkVulkan = {str(native and launch_flag == "-vulkan").lower()}\n'
                            f'NorthlightBenchmarkScreenshot = {str(screenshot).lower()}\n', encoding='ascii')
    inputs[scene_config.name] = live.digest(scene_config)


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
    return {'file': path.name, 'stage': 'world before bloom and UI', 'width': width, 'height': height,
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


def vulkan_game_screenshot(directory, output, resolution, done_ns):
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


def backend_evidence(args, output):
    lines = live.log_lines(output / live.LOG)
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
        backdrop = any('Northlight D3D11 native backdrop weather lens' in line for line in passes)
        if getattr(args, 'menu_weather', False) and not backdrop:
            raise ValueError('The dwarf character-menu backdrop did not render its snow lens')
        return {'renderer_active': active, 'device': device, 'world_pass': frame,
                'water_samples': max(samples, default=0), 'tideglass_surface': any(samples),
                'water_reflection_samples': max(reflected, default=0),
                'water_rain_rings': any('Northlight D3D11 Tideglass surface rain rings' in line for line in passes),
                'weather_lens': any('Northlight D3D11 weather lens' in line for line in passes),
                'underwater': any('Northlight D3D11 Tideglass underwater' in line for line in passes),
                'magma': any('Northlight D3D11 Tideglass lava surface' in line for line in passes),
                'sky_dome': any('Northlight D3D11 native sky dome palette' in line for line in passes),
                'cloud_shadows': any('Northlight D3D11 cloud layer coverage=' in line for line in passes),
                'sky_clouds': any('Northlight D3D11 cloud layer coverage=' in line and 'artwork=1' in line for line in passes),
                'fog_banks': any('Northlight D3D11 regional fog banks' in line for line in passes),
                'linear_hdr_hud': any('Northlight D3D11 linear HDR HUD blend' in line for line in passes),
                'native_local_lights': any('Northlight D3D11 native local-light ownership active' in line for line in passes),
                'celestial_glare': any('Northlight D3D11 native-anchored late glare' in line for line in passes),
                'menu_weather': backdrop,
                'hdr_output': next((line for line in passes if 'FP16 scRGB presentation active' in line or
                                    'HDR requested, output is SDR' in line), '')}
    active = any(line.startswith('D3D9 device wrapped.') for line in lines)
    hdr = any(line.startswith('HDR experimental requested=1 active=1 ') for line in lines)
    effects = getattr(args, 'effects', None)
    if effects is not None and args.case != 'x64-vklayer':
        _, settings, _, master = gameplay_runtime.d3d9_quality(lines)
        observed = settings.get('Effects')
        if args.case not in NORTHLIGHT_D3D9_CASES or not (active and master and observed == effects):
            raise ValueError(f'Expected a healthy wrapped Northlight D3D9 device with Effects={effects} '
                             f'in {live.LOG} (observed Effects={observed})')
    if getattr(args, 'render_profile', False) and args.case in NORTHLIGHT_D3D9_CASES:
        profile = next((line for line in reversed(lines) if line.startswith('PROFILE effective ')), '')
        if not (active and profile.startswith('PROFILE effective diagnostics=1 renderProfile=1 replayProbe=0 ')):
            raise ValueError('Expected active Northlight RenderProfile with diagnostics enabled')
    if args.case.endswith('-dxvk'):
        backend = [line for line in lines if line.startswith('BACKEND selected=') and ' rules=dxvk ' in line
                   and line.endswith(' fallback=0')]
        stream = any(line.startswith('CSTREAM active ') and ' frameSkip=0 ' in line for line in lines)
        if not (backend and stream and active) or hdr:
            raise ValueError('Expected active DXVK SDR effects and CommandStream with frame skipping off')
        log = next((output / name for name in LOGS[-2:] if (output / name).is_file()), output / LOGS[-2])
        return {'renderer_active': active, 'adapter': live.dxvk_adapter(log, args.dxvk_adapter), 'backend': backend[-1]}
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
            if (output / 'northlight-vklayer.log').exists():
                raise ValueError('The stock Vulkan case loaded the Northlight Vulkan layer')
        elif args.case == 'x64-vklayer':
            layer = live.log_lines(output / 'northlight-vklayer.log')
            if lines or not any('LAYER VK_LAYER_NORTHLIGHT loaded into ' in line and
                                'wowclient64.exe ' in line.lower() for line in layer):
                raise ValueError('Expected the Northlight player layer in the stock Vulkan client')
            manifest = next((match for line in layer if (match := re.search(
                r'MANIFEST (.+) records=(\d+) spirvFilesHashed=(\d+)', line))), None)
            if (not manifest or Path(manifest[1]) != args.vulkan_shaders or
                    not 0 < int(manifest[3]) <= int(manifest[2])):
                raise ValueError('The layer did not identify shaders from the selected client manifest')
            wsi = next((match for line in reversed(layer) if (match := re.search(
                r'WSI first present swapchain=([\da-f]+) frame=(\d+) format=(\d+) colorSpace=(\d+) scrgb=([01]) result=(-?\d+)$', line))), None)
            advertised = next((match for line in reversed(layer) if (match := re.search(
                r'WSI surface formats count=(\d+) appColorSpaceExt=([01]) scrgbAdvertised=([01])$', line))), None)
            if wsi:
                result['layer_wsi_present'] = dict(swapchain=wsi[1], frame=int(wsi[2]), format=int(wsi[3]),
                                                   color_space=int(wsi[4]), scrgb=bool(int(wsi[5])), result=int(wsi[6]))
            if getattr(args, 'private_adapter_probe', None) and (not wsi or int(wsi[6]) != 0):
                raise ValueError('The stock renderer did not present on its native Vulkan swapchain')
            if advertised:
                result['layer_wsi_formats'] = dict(count=int(advertised[1]), app_color_space_extension=bool(int(advertised[2])),
                                                   scrgb_advertised=bool(int(advertised[3])))
            disabled = next((line for line in layer if re.search(r'(?:^|\] )VULKAN world effects disabled$', line)), None)
            contact = any('CONTACTAO first injection after world pass' in line for line in layer)
            ao_variant = next((match for line in reversed(layer) if (match := re.search(
                r'\] AO active method=(\d+) quality=(\d+)', line))), None)
            haze = any('HORIZONHAZE active' in line for line in layer)
            catalogue_lamps = max((int(match[1]) for line in layer
                                   if (match := re.search(r'CATALOGUELAMPS active map=.+ count=([1-9]\d*)$', line))), default=0)
            catalogue_fog = next((match[1] for line in layer if (match := re.search(
                r'CATALOGUEFOG active map=\S+ medium=(imported|regional)$', line))), None)
            catalogue_point_shadow = next((int(match[1]) for line in layer if (match := re.search(
                r'CATALOGUEPOINTSHADOW active map=\S+ source=\d+ id=([1-9]\d*) faces=6$', line))), None)
            probe_gi = max((int(match[1]) for line in layer
                            if (match := re.search(r'LOCALPROBEGI active map=.+ probes=([1-9]\d*) spacing=8$', line))), default=0)
            probe_gi_lamps = max((int(match[1]) for line in layer if (match := re.search(
                r'LOCALPROBEGI catalogue bounce map=\S+ points=([1-9]\d*)$', line))), default=0)
            sun_shadow = any('STATICSUN active' in line for line in layer)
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
            underwater = next((match for line in layer if (match := re.search(
                r'TIDEGLASS underwater active medium=(water|slime) depth=([\d.]+)(?: source=(client|archive))?', line))), None)
            surface = any('TIDEGLASS surface active material=water prefix=verified' in line for line in layer)
            reflections = any('TIDEGLASS reflections active mode=screen-space' in line for line in layer)
            mirror = any('TIDEGLASS static mirror active source=world-cache' in line for line in layer)
            mirror_cache = next((match for line in layer if (match := re.search(
                r'TIDEGLASS static mirror ready map=(\S+) nodes=(\d+) bytes=(\d+) radius=([\d.]+)', line))), None)
            rings = any('TIDEGLASS rain rings active model=analytic' in line for line in layer)
            ship_wakes = max((int(match[1]) for line in layer if (match := re.search(
                r'TIDEGLASS ship wakes active map=\S+ boats=([1-9]\d*)$', line))), default=0)
            actor_mirror = max((int(match[1]) for line in layer if (match := re.search(
                r'TIDEGLASS actor reflection submitted flat-plane static-cache direct=([1-9]\d*) height=-?[\d.]+ faces=\d+$', line))), default=0)
            magma_receiver = max((int(match[1]) for line in layer if (match := re.search(
                r'TIDEGLASS magma receiver active material=magma draws=([1-9]\d*) prefix=verified$', line))), default=0)
            magma_surface = any('TIDEGLASS magma shade active' in line for line in layer)
            aurora = next((match for line in layer if (match := re.search(
                r'AURORA active admitted=([1-9]\d*) executed=(\d+) ribbon=([\da-f]+) mask=([\da-f]+)', line))), None)
            bloom = any('CONTACTBLOOM active' in line for line in layer)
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
            if effects is not None:
                settings = [line for line in layer if 'CONTACTAO ao.ini:' in line]
                expected = {f'strength={.6 * effects:.3f}', 'debug=0', f'haze={50 * effects}', f'bloom={effects}',
                            f'worldfog={effects}', f'regionalfog={effects}', f'nightbrightness={50 * effects}',
                            f'rainlens={effects}', f'snowlens={effects}', f'snowfrost={effects}', f'sandlens={effects}', 'hide=none'}
                if not settings or not all(expected.issubset(line.split()) for line in settings):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} settings')
                outdoor = [line for line in layer if 'OUTDOOR ao.ini:' in line]
                if not outdoor or not all(f'fogclouds={effects}' in line.split() for line in outdoor):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} fog banks setting')
                sky = [line for line in layer if 'SKYCLOUDS ao.ini:' in line]
                if not sky or not all(f'skyclouds={effects}' in line.split() for line in sky):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} sky clouds setting')
                water = [line for line in layer if 'TIDEGLASS ao.ini:' in line]
                if not water or not all(f'tideglassunderwater={effects}' in line.split() for line in water):
                    raise ValueError(f'The Vulkan layer did not confirm its staged Effects={effects} underwater setting')
                if effects == 0 and (not disabled or any((contact, haze, bloom, world_fog, regional_fog, fog_terrain,
                                                          fog_noise, fog_clouds, sky_clouds, haze_edge, haze_solar, rain_fog,
                                                          actor_ao, underwater, surface, reflections, mirror, rings, aurora,
                                                          night_brightness, catalogue_lamps, catalogue_fog, catalogue_point_shadow,
                                                          probe_gi, probe_gi_lamps, actor_mirror, magma_receiver, magma_surface,
                                                          rain, snow, frost, sand,
                                                          sun_shadow, far_sun_shadow, actor_sun_draws, actor_sun_batches,
                                                          fog_sun_shadow, fog_depth_filter,
                                                          solar_glare, lunar_glare, ship_wakes))):
                    raise ValueError('Expected the Vulkan layer to confirm Effects=0 with no injected world effects')
                if effects == 1 and (disabled or not (contact and bloom)):
                    raise ValueError('Expected an active Vulkan layer world pass with Effects=1')
            world = disabled or next((line for line in layer if 'EFFECTHOST frame over colour view ' in line and 'ok=1' in line), None)
            if not world or any('a pass could not be recorded' in line for line in layer):
                raise ValueError('The Vulkan layer did not record a successful world pass')
            if not any(f'SHOT wrote {args.resolution} world target' in line for line in layer):
                raise ValueError('Missing completed Vulkan world snapshot in the layer log')
            if haze_strength is not None:
                profiles = [line.split() for line in layer if 'CONTACTAO ao.ini:' in line]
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
            result.update(layer_loaded=True, world_pass=world, shaders_hashed=int(manifest[3]),
                          contact_ao=contact, horizon_haze=haze, haze_edge=haze_edge, haze_solar=haze_solar,
                          bloom=bloom, world_fog=world_fog, rain_fog=rain_fog, fog_clouds=fog_clouds, sky_clouds=sky_clouds,
                          regional_fog=regional_fog, night_brightness=night_brightness, rain_lens=rain,
                          snow_lens=snow, snow_frost=frost, sand_lens=sand, catalogue_lamps=catalogue_lamps,
                          catalogue_fog=catalogue_fog, catalogue_point_shadow=catalogue_point_shadow,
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


def measure(args, scene, output, client, report):
    game, launch_flag, window_class = CASES[args.case]
    world, count = SCENES[scene]
    command = [sys.executable, '-u', fixture.__file__, '--auth-port', '0', '--scene', world, '--gameplay-benchmark']
    if world in (fixture.HARBOUR, fixture.MAGMA, fixture.AURORA):
        command.append('--flying')
    if getattr(args, 'rain', False):
        command.append('--rain')
    if getattr(args, 'weather', None):
        command += ['--weather', args.weather]
    if getattr(args, 'spell_visual_kit', None) is not None:
        command += ['--spell-visual-kit', str(args.spell_visual_kit)]
    if getattr(args, 'world_minute', fixture.WORLD_MINUTE) != fixture.WORLD_MINUTE:
        command += ['--world-minute', str(args.world_minute)]
    if getattr(args, 'menu_weather', False):
        command += ['--menu-race', '3']
    if world == 'crowd':
        command += ['--crowd-size', str(count)]
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(('DXVK_', 'GX_VULKAN_', 'WOW_DEV_', 'NORTHLIGHT_'))}
    private = args.desktop == 'private'
    if getattr(args, 'present_intervals', False) and args.case in ('x86-dxvk', 'x64-dxvk'):
        env['NORTHLIGHT_FRAME_INTERVALS'] = '1'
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
            if getattr(args, 'stock_spell_fog', None) is not None:
                env['NORTHLIGHT_VKLAYER_SPELL_FOG'] = str(args.stock_spell_fog)
                if getattr(args, 'spell_visual_kit', None) is not None:
                    env['NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE'] = str(args.stock_spell_fog)
            if getattr(args, 'require_water_reflections', False):
                env['NORTHLIGHT_VKLAYER_TIDEGLASS_REFLECTION_VIEW'] = '1'
            elif getattr(args, 'require_static_mirror', False):
                env['NORTHLIGHT_VKLAYER_TIDEGLASS_REFLECTION_VIEW'] = '6'
        if args.case == 'x64-vklayer' and scene == 'aurora':
            env['NORTHLIGHT_VKLAYER_AURORA_CAPTURE'] = '1'
        if args.case == 'x64-vklayer' and args.effects is not None:
            # The layer reads its INI on Present. Match it on the first frame as well.
            env.update(NORTHLIGHT_VKLAYER_AO_STRENGTH=str(100 * args.effects),
                       NORTHLIGHT_VKLAYER_HAZE=str(50 * args.effects), NORTHLIGHT_VKLAYER_BLOOM=str(args.effects),
                       NORTHLIGHT_VKLAYER_WORLDFOG=str(args.effects), NORTHLIGHT_VKLAYER_REGIONALFOG=str(args.effects),
                       NORTHLIGHT_VKLAYER_FOGCLOUDS=str(args.effects), NORTHLIGHT_VKLAYER_SKYCLOUDS=str(args.effects),
                       NORTHLIGHT_VKLAYER_NIGHT_BRIGHTNESS=str(50 * args.effects), NORTHLIGHT_VKLAYER_RAIN_LENS=str(args.effects),
                       NORTHLIGHT_VKLAYER_TIDEGLASS_UNDERWATER=str(args.effects),
                       NORTHLIGHT_VKLAYER_SNOW_LENS=str(args.effects), NORTHLIGHT_VKLAYER_SNOW_FROST=str(args.effects),
                       NORTHLIGHT_VKLAYER_SAND_LENS=str(args.effects))
            if args.effects == 0:
                env.update(NORTHLIGHT_VKLAYER_CATALOGUE_LAMPS='0', NORTHLIGHT_VKLAYER_CATALOGUE_FOG='0',
                           NORTHLIGHT_VKLAYER_PROBE_GI='0', NORTHLIGHT_VKLAYER_WMO_CAVITY='0',
                           NORTHLIGHT_VKLAYER_STATIC_SHADOWS='0', NORTHLIGHT_VKLAYER_ACTOR_SHADOWS='0',
                           NORTHLIGHT_VKLAYER_CELESTIALEFFECTS='0', NORTHLIGHT_VKLAYER_TIDEGLASS_WAKES='0')
        if args.case == 'x64-vklayer' and getattr(args, 'horizon_haze', None) is not None:
            env['NORTHLIGHT_VKLAYER_HAZE'] = str(args.horizon_haze)
        env.update(GX_VULKAN_SHADERS=str(args.vulkan_shaders),
                   NORTHLIGHT_VULKAN_SCRGB=str(int(args.case == 'native-vulkan-hdr')))
        if args.render_profile:
            env['NORTHLIGHT_TEST_VULKAN_DENSE_PROFILE'] = '1'
        report['runtime_sha256']['Vulkan manifest.txt'] = live.digest(args.vulkan_shaders / 'manifest.txt')
    graphics = args.graphics.read_text(encoding='utf-8-sig')
    installed_config = args.client / 'WTF' / 'Config.wtf'
    consent = re.compile(r'SET (?:readTOS|readEULA|readTerminationWithoutNotice) "[01]"', re.I)
    profile_lines = [line for line in graphics.splitlines() if not consent.fullmatch(line)]
    if args.case in ('stock-vulkan', 'x64-vklayer'):
        profile_lines.append('SET gxDxgiPresent "0"')
    config = live.graphics_profile('\n'.join(profile_lines), args.resolution, args.msaa, args.locale, args.maximize)
    if installed_config.is_file():
        config += ''.join(line + '\n' for line in installed_config.read_text(encoding='utf-8-sig').splitlines()
                          if consent.fullmatch(line))
    config += 'SET lastCharacterIndex "1"\nSET checkAddonVersion "0"\n'
    screenshot = args.case in VULKAN_SDR_CASES and getattr(args, 'capture_frame', False)
    if screenshot:
        (client / 'Screenshots').mkdir()
        config += 'SET screenshotFormat "tga"\n'
    if scene == 'underwater':
        config += 'SET cameraWaterCollision "0"\n'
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
        (output / 'launch-Config.wtf').write_bytes(launch_config)
        (client / live.realmlist_path(args.locale)).write_text(live.realmlist_config(endpoint), encoding='ascii')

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
        if private_native and not scripted_login:
            # A cold linked client can create its window long before the login form.
            login_start += min(48, args.timeout - 42)
        while process.poll() is None and time.monotonic() - start < args.timeout:
            if desktop:
                desktop.confirm_inactive()
            hwnd = next(iter(live.process_windows(process.pid, window_class)), None)
            now = time.monotonic()
            events = live.log_lines(server_log)
            if getattr(args, 'menu_weather', False) and menu_ready_at is None and 'CHAR_LIST' in events:
                menu_ready_at = now + 12
            spawned = spawned or any(line.startswith('PLAYER_SPAWN ') for line in events)
            armed = armed or any(line.startswith('BENCH_ARM ') for line in events)
            spell_capture = getattr(args, 'spell_visual_kit', None) is not None and any(
                line.startswith('SPELL_VISUAL_SENT ') for line in events)
            if armed and args.case == 'x64-vklayer' and (scene == 'aurora' or spell_capture) and not command_capture:
                (client / 'northlight' / 'capture.request').touch()
                command_capture = True
            if armed and args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False) and not (output / 'capture.request').exists():
                (output / 'capture.request').touch()
            if hwnd:
                report['runtime']['window_class'] = window_class
                if scripted_login and 'REALM_LIST_SENT' in events and not report.get('private_input_focus'):
                    report['private_input_focus'] = desktop.focus_window(hwnd)
                if desktop and not scripted_login and 'login' not in actions:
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
                enter_world = not scripted_login and (not getattr(args, 'menu_weather', False)
                                                      or (menu_ready_at is not None and now >= menu_ready_at))
                live.advance_login(hwnd, events, actions, login_start, now, enter_world=enter_world,
                                   slow_login=True, submit_credentials=not scripted_login)
            elif spawned:
                focus.append((fixture.benchmark_clock_ns(), False, None))
            elif desktop and now >= next_placement:
                next_placement = now + 1
                if failure := startup_display_failure(process.pid):
                    report['startup_dialog'] = failure
                    raise ValueError(f'Client startup failed on the inactive desktop ({failure})')
            if 'BENCH_PAYLOAD complete' in events:
                break
            time.sleep(.1)
        else:
            last_event = events[-1] if events else 'none'
            raise ValueError(f'Client exited or did not finish timing within {args.timeout}s (last event: {last_event})')
        report['runtime']['d3d9on12_loaded'] = gameplay_runtime.d3d9on12_loaded(process.pid)
        timing, frames = read_timing(events, scene)
        ticks = timing['phase_tick_ns']
        observed = [(focused, size) for tick, focused, size in focus if ticks['start'] <= tick <= ticks['done']]
        check_window(report, observed, expected_size, foreground=foreground)
        report.update(timing)
        report['timing_scope'] = 'Lua OnUpdate intervals'
        with (output / 'frame-times.csv').open('x', encoding='ascii', newline='') as file:
            rows = csv.writer(file)
            rows.writerow(('frame', 'game_frame_ms'))
            rows.writerows(enumerate(frames, 1))
        if args.case == 'x64-vklayer':
            # The readback waits for the GPU. Request it after timing has completed.
            layer_dir = client / 'northlight'
            (layer_dir / 'shot.request').touch()
            deadline = time.monotonic() + 10
            while process.poll() is None and time.monotonic() < deadline:
                if (layer_dir / 'shot.bmp').is_file() and any('SHOT wrote ' in line for line in
                        live.log_lines(layer_dir / 'northlight-vklayer.log')):
                    break
                time.sleep(.1)
            else:
                raise ValueError('The Vulkan layer did not complete a fresh in-world snapshot within 10s')
        if screenshot:
            # Fixture phase ticks use QPC. Compare the file's wall timestamp to the same endpoint.
            done_ns = time.time_ns() - (fixture.benchmark_clock_ns() - ticks['done'])
            report['frame_images'] = {'game_screenshot': vulkan_game_screenshot(
                client / 'Screenshots', output / 'game-screenshot.png', args.resolution, done_ns)}
        if launch_flag == '-vulkan' and args.render_profile:
            report['vulkan_effect_profile'] = vulkan_effect_profile(live.log_lines(client / live.LOG), ticks)
        if args.case in NORTHLIGHT_D3D9_CASES:
            renderer_lines = live.log_lines(client / live.LOG)
            anchored = any(line.startswith('FRAME interval ') and ' lastQpc=' in line for line in renderer_lines)
            require_present_timing = anchored or getattr(args, 'present_intervals', False)
            deadline = time.monotonic() + (5 if require_present_timing else 0)
            while True:
                presents = present_timing(renderer_lines, ticks, foreground=foreground)
                if presents or time.monotonic() >= deadline or process.poll() is not None:
                    break
                if desktop:
                    desktop.confirm_inactive()
                time.sleep(.1)
                renderer_lines = live.log_lines(client / live.LOG)
            if not presents and require_present_timing:
                raise ValueError('Complete Present timing was unavailable in the renderer log')
            if presents:
                report['present_timing'], intervals = presents
                with (output / 'present-frame-times.csv').open('x', encoding='ascii', newline='') as file:
                    rows = csv.writer(file)
                    rows.writerow(('present', 'interval_ms'))
                    rows.writerows(intervals)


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
                 'CatalogueLamps': 'catalogue_lamps', 'CatalogueFog': 'catalogue_fog', 'EquipmentFog': 'equipment_fog',
                 'LocalProbeGI': 'local_probe_gi',
                 'CataloguePointShadow': 'catalogue_point_shadow', 'LocalProbeGILamps': 'local_probe_gi_lamps',
                 'StaticSunShadows': 'static_sun_shadows', 'VolumeSunShadows': 'volume_sun_shadows',
                 'FarSunShadows': 'far_sun_shadows', 'DirectionalActorShadows': 'directional_actor_draws',
                 'DirectionalIndirectActorShadows': 'directional_actor_indirect_batches', 'FogDepthFilter': 'fog_depth_filter',
                 'SolarGlare': 'solar_glare', 'LunarGlare': 'lunar_glare',
                 'TideglassUnderwater': 'tideglass_underwater', 'TideglassSurface': 'tideglass_surface',
                 'TideglassReflections': 'tideglass_reflections', 'TideglassStaticMirror': 'tideglass_static_mirror',
                 'TideglassRainRings': 'tideglass_rain_rings', 'TideglassShipWakes': 'tideglass_ship_wakes',
                 'TideglassActorMirror': 'tideglass_actor_mirror_draws', 'TideglassMagma': 'tideglass_magma_surface',
                 'Aurora': 'aurora', 'SpellFog': 'spell_fog_medium', 'SpellFogAdditive': 'spell_fog_additive_medium'}
        if backend.get('tideglass_magma_receiver_draws'):
            runtime['tideglass_magma_receiver_draws'] = backend['tideglass_magma_receiver_draws']
        runtime['effects'] = {name: bool(backend.get(key)) for name, key in names.items()}
        runtime['effects']['WeatherLens'] = any(backend.get(key) for key in ('rain_lens', 'snow_lens', 'snow_frost', 'sand_lens'))
        runtime['northlight'] = ('active' if any(runtime['effects'].values())
                                 else 'inactive' if backend.get('layer_loaded') else 'unknown')
        if report.get('private_adapter_probe') and backend.get('layer_wsi_present', {}).get('result') == 0:
            runtime['dxvk'] = 'adapter probe only'
    if report.get('case', runtime.get('case')) == 'x64-d3d11' and report.get('backend', {}).get('renderer_active'):
        runtime['northlight'] = 'active'
        runtime['presentation'] = 'HDR scRGB' if 'scRGB presentation active' in report['backend'].get('hdr_output', '') else 'SDR'
        keys = {'AO': 'ContactAO', 'bounce': 'LocalColorBounce', 'bloom': 'Bloom', 'haze': 'HorizonHaze',
                'grade': 'RegionalAppearance', 'staticShadows': 'StaticDirectionalShadows', 'probeGI': 'StaticProbeGI',
                'regionalFog': 'RegionalFog', 'lamps': 'StaticLocalLights', 'actorDraws': 'ActorCasterDraws',
                'materialDraws': 'NativeMaterialRelief', 'pointCubes': 'StaticPointShadows'}
        runtime['effects'] = {keys[name]: int(value) > 0 for name, value in
                              re.findall(r'\b(\w+)=(\d+)\b', report['backend']['world_pass']) if name in keys}
        runtime['effects']['TideglassSurface'] = report['backend'].get('tideglass_surface', False)
        runtime['effects']['TideglassReflections'] = report['backend'].get('water_reflection_samples', 0) > 0
        runtime['effects']['TideglassRainRings'] = report['backend'].get('water_rain_rings', False)
        runtime['effects']['WeatherLens'] = report['backend'].get('weather_lens', False)
        runtime['effects']['TideglassUnderwater'] = report['backend'].get('underwater', False)
        runtime['effects']['SkyDome'] = report['backend'].get('sky_dome', False)
        runtime['effects']['CloudShadows'] = report['backend'].get('cloud_shadows', False)
        runtime['effects']['SkyClouds'] = report['backend'].get('sky_clouds', False)
        runtime['effects']['FogClouds'] = report['backend'].get('fog_banks', False)
        runtime['effects']['LinearHDRHUD'] = report['backend'].get('linear_hdr_hud', False)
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


def attempt(args, scene):
    output = args.output / args.case / scene
    output.mkdir(parents=True)
    client = output / 'client'
    report = {'status': 'FAIL', 'case': args.case, 'scene': scene, 'resolution': args.resolution,
              'camera_route': 'left-right' if scene in ROTATING_SCENES else 'stationary',
              'msaa': args.msaa, 'locale': args.locale, 'desktop': args.desktop, 'render_profile_requested': args.render_profile,
              'effects_requested': args.effects,
              'horizon_haze_requested': getattr(args, 'horizon_haze', None),
              'spell_visual_kit': getattr(args, 'spell_visual_kit', None),
              'stock_spell_fog_requested': getattr(args, 'stock_spell_fog', None),
              'world_minute': getattr(args, 'world_minute', fixture.WORLD_MINUTE),
              'focus_mode': 'foreground' if args.desktop == 'foreground' else 'background',
              'runtime': {'case': args.case, 'client_executable': CASES[args.case][0], 'client_bits': None}}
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
    if 'error' not in report:
        try:
            if report['spell_visual_kit'] is not None:
                marker = f"SPELL_VISUAL_SENT kit={report['spell_visual_kit']} actors="
                report['spell_visual_dispatches'] = sum(line.startswith(marker)
                                                         for line in live.log_lines(output / 'server.log'))
                if not report['spell_visual_dispatches']:
                    raise ValueError('The fixture did not send the requested spell visual')
            report['backend'] = backend_evidence(args, output)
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
            elif args.case == 'x64-d3d11' and getattr(args, 'capture_frame', False):
                from d3d11_frame_image import verify
                report['frame_images'] = verify(output, args.effects != 0)
            if (scene == 'underwater' and args.case == 'x64-d3d11' and args.effects != 0
                    and not report['backend']['underwater']):
                raise ValueError('The underwater fixture did not render the Tideglass underwater pass')
            if scene=='magma' and args.case=='x64-d3d11' and args.effects!=0 and not report['backend']['magma']:
                raise ValueError('The magma fixture did not render the Tideglass lava surface')
            if args.case == 'x64-d3d11' and getattr(args, 'require_water_reflections', False):
                if not report['backend'].get('water_reflection_samples'):
                    raise ValueError('No reflected scenery samples passed the water mask')
                if args.capture_frame and not report['frame_images'].get('water-reflection', {}).get('colored_pixels'):
                    raise ValueError('The captured water reflection contains no colored scenery')
            report['status'] = 'PASS'
        except (OSError, ValueError) as error:
            report['error'] = str(error)
    write_runtime(output, report)
    live.write_json(output / 'result.json', report)
    details = [report['error']] if 'error' in report else []
    if args.case.endswith('-dxvk'):
        details.extend(f'{key}={report["runtime"][key]}' for key in ('northlight', 'dxvk'))
    print(f'{report["status"]}: {output / "result.json"}' +
          (' (' + ', '.join(details) + ')' if details else ''), flush=True)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--case', choices=CASES, required=True)
    parser.add_argument('--scene', choices=SCENES, nargs='+', default=tuple(name for name in SCENES if name not in ('underwater', 'harbour', 'magma', 'aurora')))
    parser.add_argument('--client', type=Path, default=live.fp.client_root(required=False))
    parser.add_argument('--data', type=Path, help='Use MPQs from this Data directory instead of the installed client Data')
    parser.add_argument('--locale', help='Client locale, such as enUS, when Data holds several (default: the only one)')
    parser.add_argument('--runtime', type=Path, help='Unpacked Northlight runtime or player package')
    parser.add_argument('--backend', type=Path, help='DXVK d3d9.dll with the same bitness as the proxy')
    parser.add_argument('--private-adapter-probe', type=Path,
                        help='DXVK d3d9.dll for the stock client legacy adapter probe on an inactive desktop')
    parser.add_argument('--dxvk-adapter', help='Optional DXVK device name filter')
    parser.add_argument('--vulkan-shaders', type=Path, help='Native Vulkan shader set containing manifest.txt')
    parser.add_argument('--graphics', type=Path, default=FIXTURES / 'gameplay-4k.wtf',
                        help='Override the versioned benchmark graphics preset')
    parser.add_argument('--output', type=Path, required=True, help='New output directory')
    parser.add_argument('--resolution', choices=('1280x720', '1920x1080', '2560x1440', '3840x2160'), default='3840x2160',
                        help='Maximized when it equals the primary display, otherwise windowed')
    parser.add_argument('--desktop', choices=('private', 'interactive', 'foreground'), default='private',
                        help='Inactive desktop, interactive background, or interactive foreground timing')
    parser.add_argument('--timeout', type=int, default=180, help='Maximum client time per scene in seconds')
    parser.add_argument('--present-intervals', action='store_true',
                        help='Record D3D9 proxy Present intervals with diagnostics disabled')
    parser.add_argument('--render-profile', action='store_true',
                        help='Enable Northlight per-pass timing for every scene')
    parser.add_argument('--keep-client', action='store_true', help='Retain private clients for investigation')
    parser.add_argument('--capture-frame', action=argparse.BooleanOptionalAction, default=None,
                        help='Check D3D11 frames or an in-game SDR Vulkan screenshot with HUD. '
                             'Enabled by default for x64-d3d11 and x64-vklayer')
    parser.add_argument('--msaa', type=int, choices=(1, 2, 4, 8), default=1)
    weather = parser.add_mutually_exclusive_group()
    weather.add_argument('--rain', action='store_true', help='Run the scene with the heavy rain fixture')
    weather.add_argument('--weather', choices=fixture.WEATHER_STATES, help='Run the scene with a heavy weather fixture')
    parser.add_argument('--world-minute', type=int, choices=range(1440), default=fixture.WORLD_MINUTE,
                        metavar='0..1439', help='Frozen world clock, in minutes after midnight')
    parser.add_argument('--menu-weather', action='store_true', help='Verify dwarf-menu snow before the D3D11 world fixture')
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
    parser.add_argument('--effects', type=int, choices=(0, 1),
                        help='Override and verify effects for Northlight D3D9, D3D11 or the stock Vulkan layer')
    parser.add_argument('--horizon-haze', type=int, choices=range(101), metavar='0..100',
                        help='Set and verify Horizon Haze strength on either SDR Northlight Vulkan backend')
    parser.add_argument('--spell-visual-kit', type=int, metavar='ID',
                        help='Play the selected installed SpellVisualKit on fixture actors')
    parser.add_argument('--stock-spell-fog', type=int, choices=(0, 1), help='Set the stock Vulkan SpellFog opt-in')
    args = parser.parse_args()
    if args.private_adapter_probe and (args.case != 'x64-vklayer' or args.desktop != 'private'):
        parser.error('--private-adapter-probe requires the stock Vulkan layer on an inactive desktop')
    if args.stock_spell_fog is not None and args.case != 'x64-vklayer':
        parser.error('--stock-spell-fog requires x64-vklayer')
    if args.spell_visual_kit is not None and (args.case not in ('x64-vklayer', 'native-vulkan', 'native-vulkan-hdr')
                                             or not 1 <= args.spell_visual_kit <= 0xFFFFFFFF):
        parser.error('--spell-visual-kit requires a Vulkan Northlight case and a positive uint32')
    if args.horizon_haze is not None and (args.case not in ('native-vulkan', 'x64-vklayer') or args.effects is not None):
        parser.error('--horizon-haze requires native-vulkan or x64-vklayer and is independent of --effects')
    if args.menu_weather and args.case != 'x64-d3d11':
        parser.error('--menu-weather requires the x64-d3d11 case')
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
    if args.present_intervals and args.case not in ('x86-dxvk', 'x64-dxvk'):
        parser.error('--present-intervals requires a D3D9 proxy case')
    if args.capture_frame is None:
        args.capture_frame = args.case in ('x64-d3d11', 'x64-vklayer')
    if args.capture_frame and args.case not in (*VULKAN_SDR_CASES, 'x64-d3d11'):
        parser.error('--capture-frame requires the x64-d3d11 add-on or an SDR Vulkan case')
    if args.render_profile and args.case not in NORTHLIGHT_D3D9_CASES and args.case not in ('native-vulkan', 'native-vulkan-hdr'):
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
    for source in (args.client, args.data, args.runtime, args.vulkan_shaders):
        if source and (args.output.is_relative_to(source.resolve()) or source.resolve().is_relative_to(args.output)):
            parser.error('Benchmark output must be disjoint from client, runtime and shader inputs')
    args.output.mkdir(parents=True, exist_ok=False)
    reports = [attempt(args, scene) for scene in args.scene]
    passed = all(report['status'] == 'PASS' for report in reports)
    live.write_json(args.output / 'summary.json', {'status': 'PASS' if passed else 'FAIL', 'runs': reports})
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
