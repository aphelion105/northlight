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
import subprocess
import sys
import time

import run_northrend_baseline as live
import northrend_fixture_server as fixture
import gameplay_runtime
import client_archives

SCENES = {
    'crowd8': ('crowd', fixture.SMALL_BENCHMARK_CROWD),
    'crowd128': ('crowd', fixture.DEFAULT_CROWD_SIZE),
    'crowd512': ('m2-stress', fixture.M2_STRESS_SIZE),
    'ratchet': (fixture.RATCHET_PAN, fixture.RATCHET_CROWD_SIZE),
    'valgarde': (fixture.VALGARDE, fixture.VALGARDE_CROWD_SIZE),
}
ROTATING_SCENES = frozenset({'ratchet', 'valgarde'})
CASES = {
    'stock-x86': ('Wow.exe', '', 'GxWindowClassD3d'),
    'stock-x64': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'stock-vulkan': ('WowClient64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'x86-dxvk': ('Wow.exe', '', 'GxWindowClassD3d'),
    'x64-dxvk': ('WowClient64.exe', '-d3d9', 'GxWindowClassD3d'),
    'native-d3d9ex': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-d3d9ex-hdr': ('WowClientNorthlight64.exe', '-d3d9ex', 'GxWindowClassD3d9Ex'),
    'native-vulkan': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
    'native-vulkan-hdr': ('WowClientNorthlight64.exe', '-vulkan', 'GxWindowClassVulkan'),
}
NORTHLIGHT_D3D9_CASES = frozenset({'x86-dxvk', 'x64-dxvk', 'native-d3d9ex', 'native-d3d9ex-hdr'})
ADDON = 'NorthlightGameplayBenchmark'
FIXTURES = Path(__file__).with_name('fixtures') / 'gameplay-benchmark'
RUNTIME_FILES = ('northlight-assets.bin', 'northlight-quality.ini', 'celestial-profiles.ini',
                 'shadow-range-profiles.ini', 'water-core.dll', 'water.ini', 'water-host.ini')
LOGS = (live.LOG, 'water-core.log', 'Logs/gx.log', 'Logs/vulkan.log', 'Logs/wow_client.log', 'Logs/GlueXML.log', 'Logs/Extensions.log',
        'Logs/DevLua.log', 'Wow_d3d9.log', 'WowClient64_d3d9.log')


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
    stock = args.case.startswith('stock-')
    proxy = args.case.endswith('-dxvk')
    native = args.case.startswith('native-')
    runtime = args.runtime
    base_game = game if not native else 'Wow.exe'
    scene_id, _ = SCENES[scene]
    world = fixture.map_for(scene_id)[2]
    tiles = live.RATCHET_TILES if scene == 'ratchet' else None
    if scene_id == fixture.VALGARDE:
        # Three neighboring tiles in each direction cover the preset's far clip.
        x, y = map(int, fixture.VALGARDE_TILE.split('_'))
        tiles = {f'{tx}_{ty}' for tx in range(x - 3, x + 4) for ty in range(y - 3, y + 4)}
    files = {}
    for relative in live.copies(args.client, None if stock else world, base_game, tiles, data=args.data):
        if stock and relative.parts[0] != 'Data' and relative.name not in (
                game, 'Wow.exe', 'WardenWorker32.exe', 'Battle.net.dll', 'DivxDecoder.dll',
                'XvidDecoder.dll', 'msvcr80.dll', 'Microsoft.VC80.CRT.manifest'):
            continue
        if native and relative.name == base_game:
            continue
        files[relative] = args.data / relative.relative_to('Data') if relative.parts[0] == 'Data' else args.client / relative
    if not stock:
        if scene_id == fixture.VALGARDE and Path(f'world-cache/{world}/{fixture.VALGARDE_TILE}.fg3') not in files:
            raise ValueError('Missing the Valgarde static geometry tile')
        if not any(path.parts[:2] == ('world-cache', world) and path.suffix == '.fg3' for path in files):
            raise ValueError(f'The benchmark needs the installed {world} static geometry cache')
        for name in (*RUNTIME_FILES, game if native else 'd3d9.dll'):
            path = runtime / name
            if path.is_file() or name in ('northlight-assets.bin', 'd3d9.dll', game):
                files[Path(name)] = path
        for preset in sorted((runtime / 'appearance-presets').glob('*.ini')):
            if preset.is_file():
                files[preset.relative_to(runtime)] = preset
    if proxy:
        files[Path('backend_d3d9.dll')] = args.backend
    if Path(game) not in files:
        raise ValueError(f'Missing {game} in the input client')
    pe_client = 'Wow.exe' if game == 'Wow.exe' else 'WowClient64.exe'
    live.stage_pe(files[Path(game)], pe_client)
    report['runtime']['client_bits'] = 32 if pe_client == 'Wow.exe' else 64
    for name in ('d3d9.dll', 'backend_d3d9.dll'):
        if Path(name) in files:
            live.stage_pe(files[Path(name)], pe_client)

    inputs = report['runtime_sha256'] = {}
    for relative, source in files.items():
        target = client / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        if live.shared_asset(relative):
            live.link_asset(source, target)
        else:
            shutil.copyfile(source, target)
            inputs[relative.as_posix()] = live.digest(target)

    if (client / 'water-core.dll').is_file():
        archive_list = client / 'northlight-water-archives.txt'
        archives = client_archives.chain(client, locale='enGB')
        archive_list.write_text(''.join(f'./{path.relative_to(client).as_posix()}\n' for path in archives), encoding='utf-8')
        inputs[archive_list.name] = live.digest(archive_list)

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
        quality = client / 'northlight-quality.ini'
        template = quality if quality.is_file() else live.fp.RENDERER / 'windows-package' / quality.name
        profile = template.read_text(encoding='utf-8-sig')
        settings = {'CommandStream': int(proxy or launch_flag == '-vulkan'), 'StreamFrameSkip': 0, 'RenderProfile': int(args.render_profile)}
        if getattr(args, 'effects', None) is not None:
            settings['Effects'] = args.effects
        if args.render_profile:
            settings.update(Diagnostics=1, DiagReplayProbe=0)
        elif getattr(args, 'present_intervals', False):
            settings.update(Diagnostics=0, DiagReplayProbe=0)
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
    (addon / 'Scene.lua').write_text(f'NorthlightBenchmarkRotate = {str(scene in ROTATING_SCENES).lower()}\n'
                                   f'NorthlightBenchmarkVulkan = {str(launch_flag == "-vulkan").lower()}\n', encoding='ascii')


def vulkan_log(output):
    return live.log_lines(output / 'vulkan.log') or live.log_lines(output / 'wow_client.log')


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
    active = any(line.startswith('D3D9 device wrapped.') for line in lines)
    hdr = any(line.startswith('HDR experimental requested=1 active=1 ') for line in lines)
    effects = getattr(args, 'effects', None)
    if effects is not None:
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
        else:
            submission = next((line for line in reversed(vk_lines) if 'separate submission=' in line), '')
            if 'separate submission=1 skip delayed presents=0' not in submission:
                raise ValueError('Expected native Vulkan CommandStream with frame skipping off')
            result['submission'] = submission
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
    if world == 'crowd':
        command += ['--crowd-size', str(count)]
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(('DXVK_', 'GX_VULKAN_', 'WOW_DEV_', 'NORTHLIGHT_'))}
    for option, variable in (('profile_updates', 'NORTHLIGHT_PROFILE_UPDATES'),
                             ('shader_top', 'NORTHLIGHT_PROFILE_SHADER_TOP'), ('shader_pair', 'NORTHLIGHT_PROFILE_SHADER_PAIR'),
                             ('profile_game_scene', 'NORTHLIGHT_PROFILE_GAME_SCENE')):
        if value := getattr(args, option, None):
            env[variable] = '1' if value is True else str(value)
            report.setdefault('profile_options', {})[variable] = env[variable]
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
        env.update(GX_VULKAN_SHADERS=str(args.vulkan_shaders),
                   NORTHLIGHT_VULKAN_SCRGB=str(int(args.case == 'native-vulkan-hdr')))
        if args.render_profile:
            env['NORTHLIGHT_TEST_VULKAN_DENSE_PROFILE'] = '1'
        report['runtime_sha256']['Vulkan manifest.txt'] = live.digest(args.vulkan_shaders / 'manifest.txt')
    graphics = args.graphics.read_text(encoding='utf-8-sig')
    installed_config = args.client / 'WTF' / 'Config.wtf'
    consent = re.compile(r'SET (?:readTOS|readEULA|readTerminationWithoutNotice) "[01]"', re.I)
    profile_lines = [line for line in graphics.splitlines() if not consent.fullmatch(line)]
    config = live.graphics_profile('\n'.join(profile_lines), args.resolution, 1, args.locale, args.maximize)
    if installed_config.is_file():
        config += ''.join(line + '\n' for line in installed_config.read_text(encoding='utf-8-sig').splitlines()
                          if consent.fullmatch(line))
    config += 'SET lastCharacterIndex "1"\nSET checkAddonVersion "0"\n'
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
        spawned = armed = False
        login_start = start
        if private_native and not scripted_login:
            # A cold linked client can create its window long before the login form.
            login_start += min(48, args.timeout - 42)
        while process.poll() is None and time.monotonic() - start < args.timeout:
            if desktop:
                desktop.confirm_inactive()
            hwnd = next(iter(live.process_windows(process.pid, window_class)), None)
            events = live.log_lines(server_log)
            now = time.monotonic()
            spawned = spawned or any(line.startswith('PLAYER_SPAWN ') for line in events)
            armed = armed or any(line.startswith('BENCH_ARM ') for line in events)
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
                live.advance_login(hwnd, events, actions, login_start, now, enter_world=not scripted_login,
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
              'msaa': 1, 'locale': args.locale, 'desktop': args.desktop, 'render_profile_requested': args.render_profile,
              'effects_requested': args.effects,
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
        if not args.keep_client:
            live.discard_work(report, output, ('client',))
    if 'error' not in report:
        try:
            report['backend'] = backend_evidence(args, output)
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
    parser.add_argument('--scene', choices=SCENES, nargs='+', default=tuple(SCENES))
    parser.add_argument('--client', type=Path, default=live.fp.client_root(required=False))
    parser.add_argument('--data', type=Path, help='Use MPQs from this Data directory instead of the installed client Data')
    parser.add_argument('--locale', help='Client locale, such as enUS, when Data holds several (default: the only one)')
    parser.add_argument('--runtime', type=Path, help='Unpacked proxy or source-linked runtime directory')
    parser.add_argument('--backend', type=Path, help='DXVK d3d9.dll with the same bitness as the proxy')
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
    parser.add_argument('--profile-updates', action='store_true', help='Record DX9 geometry and GI update events')
    parser.add_argument('--profile-game-scene', action='store_true', help='Request deep GameScene GPU spans')
    parser.add_argument('--shader-top', type=int, choices=range(1, 65), metavar='1..64', help='Report the top original DX9 shader pairs')
    parser.add_argument('--shader-pair', metavar='VS:PS', help='Time one pair of 16-digit hexadecimal DX9 hashes')
    parser.add_argument('--present-intervals', action='store_true',
                        help='Record D3D9 proxy Present intervals with diagnostics disabled')
    parser.add_argument('--render-profile', action='store_true',
                        help='Enable Northlight per-pass timing for every scene')
    parser.add_argument('--keep-client', action='store_true', help='Retain private clients for investigation')
    parser.add_argument('--effects', type=int, choices=(0, 1),
                        help='Override and verify Effects for a Northlight D3D9 case (0 bypasses scene effects)')
    args = parser.parse_args()
    if args.shader_pair and not re.fullmatch(r'[0-9a-fA-F]{16}:[0-9a-fA-F]{16}', args.shader_pair):
        parser.error('--shader-pair requires two 16-digit hexadecimal hashes separated by a colon')
    if (args.profile_updates or args.profile_game_scene or args.shader_top or args.shader_pair) and (
            not args.render_profile or args.case not in ('x86-dxvk', 'x64-dxvk')):
        parser.error('DX9 shader and update probes require --render-profile on an x86-dxvk or x64-dxvk case')
    if args.present_intervals and args.case not in ('x86-dxvk', 'x64-dxvk'):
        parser.error('--present-intervals requires a D3D9 proxy case')
    if args.render_profile and args.case not in NORTHLIGHT_D3D9_CASES and args.case not in ('native-vulkan', 'native-vulkan-hdr'):
        parser.error('--render-profile requires a Northlight case')
    if args.effects is not None and args.case not in NORTHLIGHT_D3D9_CASES:
        parser.error('--effects requires a Northlight D3D9 case')
    if os.name != 'nt':
        parser.error('Live gameplay timing requires a Windows GPU and desktop session')
    if not args.client or not live.fp.is_client(args.client):
        parser.error('Set NORTHLIGHT_CLIENT or pass --client with a 3.3.5a client directory')
    if not args.case.startswith('stock-') and (not args.runtime or not args.runtime.is_dir()):
        parser.error('Northlight cases require --runtime')
    if args.case.endswith('-dxvk') and (not args.backend or not args.backend.is_file()):
        parser.error('DXVK cases require --backend')
    if CASES[args.case][1] == '-vulkan':
        game_directory = args.client if args.case == 'stock-vulkan' else args.runtime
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
