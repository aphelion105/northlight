#!/usr/bin/env python3
# northlight-test:
"""Check the gameplay benchmark's roster, timing and backend evidence gates."""
from argparse import Namespace
import ctypes
from io import StringIO
import json
import math
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import benchmark_gameplay as bench
import analyze_mrt_runs
import gameplay_runtime as runtime
import northrend_fixture_server as fixture


def events(scene):
    world, count = bench.SCENES[scene]
    players = fixture.scene_roster(world, count)
    quests = fixture.QUEST_STATUS if world == fixture.QUEST else {}
    spawn = fixture.spawn_record(players, b''.join(fixture.crowd_packets(players, quests)))
    lines = [spawn, *(f'QUEST_GIVER_STATUS guid={guid} status={status}' for guid, status in quests.items()),
             f'BENCH_ARM actors={count}', 'BENCH phase=start tick_ns=1000000000']
    if scene in bench.ROTATING_SCENES:
        lines.append('BENCH phase=right tick_ns=6000000000')
    lines += ['BENCH phase=done tick_ns=11000000000',
              f'BENCH_PAYLOAD header:1000:{500 if scene in bench.ROTATING_SCENES else 0}:10000.000']
    for first in range(1, 1001, 20):
        lines.append(f'BENCH_PAYLOAD data:{first}:' + ','.join(['10.000'] * 20))
    return lines + ['BENCH_PAYLOAD complete']


class GameplayBenchmarkTests(unittest.TestCase):
    def test_mrt_census_counts_only_consecutive_draws_and_requires_frame_trailers(self):
        def draw(ordinal, gap=0, fused=1, same=1, start=0):
            return f'D,64,{ordinal},{gap:x},a,b,4,0,0,3,{start},1,{fused},{same},100\n'
        with TemporaryDirectory() as temp:
            path = Path(temp) / 'mrt.csv'
            rows = draw(1, same=0) + draw(2, gap=1) + draw(3, gap=4) + draw(4, start=3) + draw(5, fused=0) + draw(6)
            path.write_text(rows + 'E,64,6\n')
            frame = analyze_mrt_runs.analyze(path, 64, 64)[64]
            self.assertEqual(frame['indexed'], 6)
            pair = frame['pairs']['a:b']
            self.assertEqual((pair['fused'], pair['runs'], pair['potential_saved'], pair['candidate_group_ns']), (5, 1, 1, 200))
            self.assertEqual((pair['texture'], pair['contiguous index neighbors']), (1, 1))
            for invalid in [rows, rows + 'E,64,7\n', draw(2) + 'E,64,1\n']:
                path.write_text(invalid)
                with self.assertRaises(ValueError):
                    analyze_mrt_runs.analyze(path, 64, 64)

    def test_asset_staging_copies_files_at_the_windows_hard_link_limit(self):
        symlink = OSError()
        symlink.winerror = 1314
        hardlink = OSError()
        hardlink.winerror = 1142
        with TemporaryDirectory() as temp:
            origin = Path(temp) / 'shared.fgs'
            target = Path(temp) / 'staged.fgs'
            origin.write_bytes(b'world cache fixture')
            with patch.object(Path, 'symlink_to', side_effect=symlink), patch.object(bench.live.os, 'link', side_effect=hardlink):
                bench.live.link_asset(origin, target)
            self.assertEqual(target.read_bytes(), origin.read_bytes())
            self.assertFalse(target.samefile(origin))

    def test_client_locale_follows_the_installed_locale_archive(self):
        locale_of = bench.live.data_locale
        with TemporaryDirectory() as temp:
            data = Path(temp)
            with self.assertRaisesRegex(ValueError, 'no <locale>'):
                locale_of(data)
            (data / 'dede').mkdir()
            (data / 'dede' / 'locale-dede.MPQ').write_bytes(b'MPQ')
            self.assertEqual(locale_of(data), 'deDE')
            self.assertEqual(locale_of(data, 'DEDE'), 'deDE')
            with self.assertRaisesRegex(ValueError, r'locale frFR is not installed \(found: dede\)'):
                locale_of(data, 'frFR')
            (data / 'ruRU').mkdir()
            (data / 'ruRU' / 'locale-ruRU.MPQ').write_bytes(b'MPQ')
            with self.assertRaisesRegex(ValueError, 'several locales'):
                locale_of(data)
            self.assertEqual(locale_of(data, 'ruRU'), 'ruRU')
        self.assertEqual(bench.live.realmlist_path('ruRU'), 'Data/ruRU/realmlist.wtf')
        self.assertIn('SET locale "ruRU"\n', bench.live.graphics_profile('', '1920x1080', 1, 'ruRU'))
        self.assertIn('SET locale "enGB"\n', bench.live.graphics_profile('', '1920x1080', 1))

    def test_display_sized_resolution_is_maximized(self):
        profile = bench.live.graphics_profile
        self.assertIn('SET gxmaximize "1"\n', profile('', '2560x1440', 1, 'enUS', True))
        self.assertIn('SET gxmaximize "0"\n', profile('', '3840x2160', 1, 'enUS', False))
        self.assertIn('SET gxmaximize "1"\n', profile('', '3840x2160', 1))

    def test_primary_display_uses_physical_pixels(self):
        def current_mode(device, settings, mode):
            self.assertIsNone(device)
            self.assertEqual(settings.value, 0xffffffff)
            mode._obj.width, mode._obj.height = 3840, 2160
            return True

        with patch.object(bench.ctypes, 'windll', create=True) as api:
            api.user32.GetSystemMetrics.side_effect = (2560, 1440)
            api.user32.EnumDisplaySettingsW.side_effect = current_mode
            self.assertEqual(bench.primary_display_pixels(), (3840, 2160))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows startup dialog required')
    def test_startup_detects_only_the_owned_fatal_display_dialog(self):
        message = 'Failed to find a suitable display device.  Exiting program.'

        def enumerate_controls(dialog, callback, context):
            self.assertEqual(dialog, 22)
            self.assertTrue(callback(30, context))
            self.assertFalse(callback(31, context))

        def read_control(hwnd, _, count, address, flags, timeout, _result):
            self.assertEqual((flags, timeout), (0x0002, 200))
            text = ctypes.create_unicode_buffer('OK' if hwnd == 30 else message)
            self.assertLessEqual(len(text), count)
            ctypes.memmove(address, text, ctypes.sizeof(text))
            return 1

        with patch.object(bench.live, 'process_windows', return_value=[22]) as windows, \
             patch.object(bench.ctypes.windll.user32, 'EnumChildWindows', side_effect=enumerate_controls), \
             patch.object(bench.ctypes.windll.user32, 'SendMessageTimeoutW', side_effect=read_control):
            self.assertEqual(bench.startup_display_failure(42), message)
            windows.assert_called_once_with(42, '#32770')

    def test_all_scene_receipts_match_the_fixture_roster(self):
        for scene, (_, count) in bench.SCENES.items():
            with self.subTest(scene=scene):
                result, frames = bench.read_timing(events(scene), scene)
                self.assertEqual(result['actors_queried'], count)
                self.assertEqual(result['timing'], bench.stats([10.] * 1000, 10_000))
                self.assertEqual(frames, [10.] * 1000)
                if scene in bench.ROTATING_SCENES:
                    self.assertEqual(result['sweeps']['right']['frames'], 500)
                    self.assertEqual(result['sweeps']['left']['frames'], 500)

    def test_valgarde_uses_northrend_and_two_equipped_rings(self):
        scene, count = bench.SCENES['valgarde']
        self.assertEqual(fixture.map_for(scene), (571, 495, 'Northrend'))
        x, y, _, _ = fixture.spawn_for(scene)
        self.assertEqual(f'{int(32 - y / (1600 / 3))}_{int(32 - x / (1600 / 3))}', fixture.VALGARDE_TILE)
        players = fixture.scene_roster(scene, count)
        self.assertEqual(len(players), 32)
        self.assertEqual(sum(bool(outfit) for _, _, _, outfit in players.values()), 16)
        self.assertEqual(sorted(round(math.hypot(px - x, py - y)) for _, (px, py, _, _), _, _ in players.values()),
                         [9] * 16 + [17] * 16)
        valgarde = bench.read_timing(events('valgarde'), 'valgarde')[0]
        ratchet = bench.read_timing(events('ratchet'), 'ratchet')[0]
        self.assertEqual(valgarde['sweeps'], ratchet['sweeps'])
        self.assertEqual(valgarde['phase_tick_ns'], ratchet['phase_tick_ns'])

    def test_incomplete_or_mismatched_runs_are_rejected(self):
        complete = events('ratchet')
        for index in (0, 1, 3, 6, -1):
            with self.subTest(removed=complete[index]):
                missing = complete.copy()
                del missing[index]
                with self.assertRaises(ValueError):
                    bench.read_timing(missing, 'ratchet')
        early_turn = complete.copy()
        early_turn[5] = early_turn[5].replace(':500:', ':400:')
        with self.assertRaisesRegex(ValueError, 'midpoint'):
            bench.read_timing(early_turn, 'ratchet')

    def test_worst_point_one_percent_rounds_up(self):
        values = [10.] * 999 + [22., 28.]
        timing = bench.stats(values, sum(values))
        self.assertEqual(timing['low_sample_count'], 2)
        self.assertEqual(timing['low_0_1_fps'], 40.)
        self.assertEqual(timing['worst_ms'], 28.)

    def test_frame_crossing_the_sampling_boundary_keeps_the_full_stall(self):
        lines = events('crowd8')[:3] + [
            'BENCH phase=done tick_ns=14441000000',
            'BENCH_PAYLOAD header:4:0:13441.000',
            'BENCH_PAYLOAD data:1:4000.000,3000.000,1396.000,5045.000',
            'BENCH_PAYLOAD complete',
        ]
        result, frames = bench.read_timing(lines, 'crowd8')
        self.assertEqual(frames[-1], 5045.)
        self.assertEqual(result['timing']['worst_ms'], 5045.)
        self.assertEqual(result['timing']['window_seconds'], 13.441)
        lines[3] = 'BENCH phase=done tick_ns=11000000000'
        with self.assertRaisesRegex(ValueError, 'Invalid timing markers'):
            bench.read_timing(lines, 'crowd8')

    def test_frame_crossing_the_camera_midpoint_stays_in_the_left_sweep(self):
        lines = events('ratchet')[:3] + [
            'BENCH phase=right tick_ns=7770000000',
            'BENCH phase=done tick_ns=11033000000',
            'BENCH_PAYLOAD header:4:2:10033.000',
            'BENCH_PAYLOAD data:1:4000.000,2770.000,3200.000,63.000',
            'BENCH_PAYLOAD complete',
        ]
        result, _ = bench.read_timing(lines, 'ratchet')
        self.assertEqual(result['sweeps']['left']['window_seconds'], 6.77)
        self.assertEqual(result['sweeps']['right']['window_seconds'], 3.263)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows performance counter required')
    def test_benchmark_clock_uses_the_raw_renderer_qpc_epoch(self):
        kernel = ctypes.windll.kernel32
        frequency, before, after = (ctypes.c_int64() for _ in range(3))
        self.assertTrue(kernel.QueryPerformanceFrequency(ctypes.byref(frequency)))
        self.assertTrue(kernel.QueryPerformanceCounter(ctypes.byref(before)))
        tick_ns = fixture.benchmark_clock_ns()
        self.assertTrue(kernel.QueryPerformanceCounter(ctypes.byref(after)))
        self.assertLessEqual(before.value * 1_000_000_000 // frequency.value, tick_ns)
        self.assertLessEqual(tick_ns, after.value * 1_000_000_000 // frequency.value)

    def test_present_timing_measures_frames_between_the_addon_markers(self):
        lua, _ = bench.read_timing(events('valgarde'), 'valgarde')
        self.assertEqual(lua['timing']['avg_fps'], 100)
        lines = []
        for block in range(1, 25):
            end = 120 * block
            lines.append(f'FRAME interval device=1 frame={end} enabled=0 samples=120 '
                         'meanMs=4.000 p50Ms=4.000 p95Ms=4.000 maxMs=4.000 gi=1 shadows=1 fog=1 focus=0 '
                         f'qpcHz=1000 lastPresent={end} lastQpc={end * 4} deltas=' + ','.join(['4'] * 120))
        result, frames = bench.present_timing(lines, lua['phase_tick_ns'], foreground=False)
        self.assertEqual(result['avg_fps'], 250)
        self.assertEqual(len(frames), 2500)
        self.assertEqual((frames[0], frames[-1]), ((251, 4.), (2750, 4.)))
        self.assertFalse(result['effects_enabled'])
        self.assertEqual([sweep['frames'] for sweep in result['sweeps'].values()], [1250, 1250])
        self.assertIsNone(bench.present_timing(lines[:21], lua['phase_tick_ns'], foreground=False))
        with self.assertRaisesRegex(ValueError, 'missing window'):
            bench.present_timing(lines[:7] + lines[8:], lua['phase_tick_ns'], foreground=False)

    def test_both_focus_modes_reject_changes_during_timing(self):
        size = (3840, 2160)
        for foreground in (False, True):
            observations = [(foreground, size)] * 20
            report = {'focus_mode': 'foreground' if foreground else 'background'}
            bench.check_window(report, observations, size, foreground=foreground)
            self.assertEqual(report['foreground_samples'], 20 if foreground else 0)
            observations[-1] = (not foreground, size)
            with self.assertRaisesRegex(ValueError, f'foreground in {19 if foreground else 1}/20 samples'):
                bench.check_window(report, observations, size, foreground=foreground)

    def test_window_report_identifies_size_changes_and_disappearance(self):
        size = (3840, 2160)
        observations = [(False, size)] * 18 + [(False, (1920, 1080)), (False, None)]
        report = {'focus_mode': 'background'}
        with self.assertRaisesRegex(ValueError, 'missing in 1/20 samples.*expected client size 3840x2160, '
                                    'observed 1920x1080, 3840x2160'):
            bench.check_window(report, observations, size, foreground=False)

    def test_gameplay_messages_do_not_change_ratchet_pan_markers(self):
        say = struct.pack('<II', 1, 0)
        self.assertEqual(fixture.gameplay_message(say + b'NorthlightBench:arm\0'), 'arm')
        self.assertIsNone(fixture.gameplay_message(say + b'NorthlightBench:arm\n\0'))
        pan = say + b'NorthlightRatchet:left\0'
        self.assertIsNone(fixture.gameplay_message(pan))
        self.assertEqual(fixture.ratchet_camera_marker(pan), 'left')

    def test_benchmark_overrides_the_staged_quality_file(self):
        with (TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary,
              patch.object(bench.live, 'stage_pe'), patch.object(bench.live, 'link_asset')):
            root = Path(temporary)
            data = root / 'Data'
            (data / 'enGB').mkdir(parents=True)
            (data / 'enGB/locale-enGB.MPQ').touch()
            cache = root / 'world-cache/Northrend'
            cache.mkdir(parents=True)
            (cache / '0_0.fg3').write_bytes(b'FGS3' + bytes(8))
            for name in ('Wow.exe', 'd3d9.dll', 'northlight-assets.bin'):
                (root / name).touch()
            template = root / 'northlight-quality.ini'
            original = '[Quality]\nEffects=0\nDiagnostics=0\nRenderProfile=1\nDiagReplayProbe=1\n'
            template.write_text(original, encoding='ascii')
            args = Namespace(case='x86-dxvk', client=root, data=data, runtime=root, backend=root / 'd3d9.dll')
            for requested, effects in ((True, 1), (False, 0), (False, None)):
                with self.subTest(render_profile=requested, effects=effects):
                    args.render_profile, args.effects = requested, effects
                    client = root / str(effects)
                    bench.stage(args, 'crowd8', client, {'runtime': {}})
                    settings = dict(line.split('=') for line in
                                    (client / template.name).read_text(encoding='ascii').splitlines()[1:])
                    self.assertEqual(settings['RenderProfile'], str(int(requested)))
                    self.assertEqual(settings['Effects'], str(0 if effects is None else effects))
                    self.assertEqual(settings['Diagnostics'], str(int(requested)))
                    self.assertEqual(settings['DiagReplayProbe'], str(int(not requested)))
            self.assertEqual(template.read_text(encoding='ascii'), original)

    def test_effect_options_require_a_supported_northlight_d3d9_case(self):
        with patch.dict(bench.CASES, {'future-backend': bench.CASES['native-d3d9ex']}):
            for case in ('stock-x86', 'native-vulkan', 'future-backend'):
                for option in (('--effects', '0'), ('--effects', '1'), ('--render-profile',)):
                    if case == 'native-vulkan' and option[0] == '--render-profile':
                        continue
                    argv = ['benchmark_gameplay.py', '--case', case, '--output', 'unused', *option]
                    with (self.subTest(case=case, option=option), patch.object(sys, 'argv', argv),
                          patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                        with self.assertRaises(SystemExit) as error:
                            bench.main()
                        self.assertEqual(error.exception.code, 2)
                        self.assertIn(f'{option[0]} requires a Northlight', stderr.getvalue())

    def test_effect_override_is_verified_against_the_renderer_log(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            output = Path(temporary)
            log = output / bench.live.LOG
            factory = 'NORTHLIGHT native client: D3D9 factory attached\n'
            wrapped = factory + 'D3D9 device wrapped.\n'
            quality_off = 'QUALITY preset=Quality Effects=0(file)\n'
            quality_on = 'QUALITY preset=Quality Effects=1(file)\n'
            for effects, quality in ((0, quality_off), (1, quality_on)):
                log.write_text(wrapped + quality, encoding='ascii')
                args = Namespace(case='native-d3d9ex', effects=effects)
                self.assertTrue(bench.backend_evidence(args, output)['renderer_active'])

            args = Namespace(case='native-d3d9ex', effects=0)
            for lines in (wrapped, wrapped + quality_on, factory + quality_off,
                          wrapped + quality_off + 'SETTINGS applied device=1 key=Effects previous=0 value=1\n',
                          wrapped + quality_off + 'EXTENSION fault frame=2\n'):
                with self.subTest(log=lines):
                    log.write_text(lines, encoding='ascii')
                    with self.assertRaisesRegex(ValueError, 'Effects=0'):
                        bench.backend_evidence(args, output)

    def test_native_sdr_reports_passthrough_and_hdr_requires_gpu_transfer(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            log = output / bench.live.LOG
            factory = 'NORTHLIGHT native client: D3D9 factory attached\n'
            fallback = 'X64 D3D9 passthrough: required effect capabilities unavailable\n'
            log.write_text(factory + fallback, encoding='ascii')
            evidence = bench.backend_evidence(Namespace(case='native-d3d9ex'), output)
            self.assertFalse(evidence['renderer_active'])
            self.assertEqual(evidence['passthrough'], fallback.strip())
            args = Namespace(case='native-d3d9ex-hdr')
            with self.assertRaisesRegex(ValueError, 'scRGB'):
                bench.backend_evidence(args, output)
            active = factory + 'D3D9 device wrapped.\nHDR experimental requested=1 active=1 mode=scRGB\n'
            occluded = 'HDR native DXGI Occluded frame=2 color=scRGB transfer=D3D9On12 GPU\n'
            log.write_text(active + occluded, encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'scRGB'):
                bench.backend_evidence(args, output)
            private = Namespace(case='native-d3d9ex-hdr', desktop='private')
            evidence = bench.backend_evidence(private, output)
            self.assertEqual(evidence['hdr_occluded'], occluded.strip())
            self.assertIsNone(evidence['hdr_present'])
            log.write_text(active + occluded.replace('D3D9On12 GPU', 'D3D9 CPU readback'), encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'scRGB'):
                bench.backend_evidence(private, output)
            log.write_text(active +
                           'HDR native DXGI Present frame=2 color=scRGB transfer=D3D9On12 GPU\n', encoding='ascii')
            self.assertTrue(bench.backend_evidence(args, output)['renderer_active'])
            args.render_profile = True
            with self.assertRaisesRegex(ValueError, 'RenderProfile'):
                bench.backend_evidence(args, output)
            with log.open('a', encoding='ascii') as stream:
                stream.write('PROFILE effective diagnostics=1 renderProfile=1 replayProbe=0 period=127 cpuGpuAdditive=0\n')
            self.assertTrue(bench.backend_evidence(args, output)['renderer_active'])

    def test_stock_runtime_log_records_bits_and_backend(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            report = {'runtime': {'case': 'stock-x86', 'client_executable': 'Wow.exe', 'client_bits': 32,
                                  'window_class': 'GxWindowClassD3d', 'd3d9on12_loaded': False}}
            bench.write_runtime(output, report)
            text = (output / 'client-runtime.log').read_text(encoding='utf-8')
            for marker in ('client_bits=32', 'renderer=D3D9', 'dxvk=off', 'd3d9on12=off', 'northlight=off'):
                self.assertIn(marker + '\n', text)

    def test_stock_vulkan_uses_client_log_and_rejects_hdr_or_northlight(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            log = output / 'wow_client.log'
            swapchain = 'vulkan: swapchain created 3840x2160, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE'
            present = 'vulkan: frame: first frame presented (3840x2160, 3 images)'
            args = Namespace(case='stock-vulkan')
            log.write_text(swapchain + '\n' + present + '\n', encoding='ascii')
            self.assertEqual(bench.backend_evidence(args, output)['swapchain'], swapchain)
            runtime = {'case': args.case, 'window_class': 'GxWindowClassVulkan'}
            observed = bench.gameplay_runtime.evidence(runtime, [], [], [swapchain, present], [], [])
            self.assertEqual((observed['renderer'], observed['presentation'], observed['northlight']), ('Vulkan', 'SDR', 'off'))
            renderer_log = output / bench.live.LOG
            renderer_log.write_text('Northlight active\n', encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Northlight renderer log'):
                bench.backend_evidence(args, output)
            renderer_log.unlink()
            log.write_text(swapchain.replace('B8G8R8A8_UNORM / SRGB_NONLINEAR', 'R16G16B16A16_SFLOAT / EXTENDED_SRGB_LINEAR') +
                           '\n' + present + '\n', encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Vulkan SDR'):
                bench.backend_evidence(args, output)

    def test_native_vulkan_requires_command_stream_without_frame_skipping(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            output = Path(temporary)
            log = output / 'vulkan.log'
            startup = ('vulkan: swapchain created 3840x2160, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\n'
                       'vulkan: frame: first frame presented (3840x2160, 3 images)\n')
            args = Namespace(case='native-vulkan')
            for submission in ('', 'separate submission=0 skip delayed presents=0',
                               'separate submission=1 skip delayed presents=1'):
                with self.subTest(submission=submission):
                    log.write_text(startup + submission + '\n', encoding='ascii')
                    with self.assertRaisesRegex(ValueError, 'CommandStream'):
                        bench.backend_evidence(args, output)
            submission = 'vulkan: frame: separate submission=1 skip delayed presents=0'
            log.write_text(startup + submission + '\n', encoding='ascii')
            self.assertEqual(bench.backend_evidence(args, output)['submission'], submission)
            hdr = Namespace(case='native-vulkan-hdr')
            with self.assertRaisesRegex(ValueError, 'HDR scRGB'):
                bench.backend_evidence(hdr, output)
            hdr_startup = startup.replace('B8G8R8A8_UNORM / SRGB_NONLINEAR',
                                          'R16G16B16A16_SFLOAT / EXTENDED_SRGB_LINEAR')
            log.write_text(hdr_startup + submission + '\n', encoding='ascii')
            self.assertEqual(bench.backend_evidence(hdr, output)['swapchain'], hdr_startup.splitlines()[0])

    def test_game_screenshot_requires_fresh_complete_detailed_pixels_at_requested_size(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            directory = Path(temporary)
            path = directory / 'WoWScrnShot_fixture.tga'
            png = directory / 'game-screenshot.png'
            width, height = 64, 40
            header = struct.pack('<BBB9xHHBB', 0, 0, 2, width, height, 24, 0x20)
            footer = bytes(8) + b'TRUEVISION-XFILE.\0'
            flat = bytes(width * height * 3)
            gradient = bytes(value for x in range(width) for value in [x * 4] * 3) * height

            with self.assertRaisesRegex(ValueError, 'one fresh'):
                bench.game_screenshot(directory, png, '64x40', 0)
            path.write_bytes(header + gradient + footer)
            with self.assertRaisesRegex(ValueError, 'one fresh'):
                bench.game_screenshot(directory, png, '64x40', path.stat().st_mtime_ns + 1)
            with self.assertRaisesRegex(ValueError, 'received 64x40'):
                bench.game_screenshot(directory, png, '128x80', 0)
            path.write_bytes(header + gradient)
            with self.assertRaisesRegex(ValueError, 'Incomplete'):
                bench.game_screenshot(directory, png, '64x40', 0)
            path.write_bytes(header + flat + footer)
            with self.assertRaisesRegex(ValueError, 'insufficient visible detail'):
                bench.game_screenshot(directory, png, '64x40', 0)

            path.write_bytes(header + gradient + footer)
            image = bench.game_screenshot(directory, png, '64x40', 0)
            self.assertEqual(image['stage'], 'in-game SDR screenshot with HUD')
            self.assertEqual(image['sha256'], bench.live.digest(png))
            self.assertEqual(png.read_bytes()[:8], b'\x89PNG\r\n\x1a\n')
            self.assertEqual(image['terrain_nonblack'], 1.)

    def test_vulkan_effect_profile_uses_retirement_window_and_accounts_for_sparse_passes(self):
        lines = [
            'VULKAN_PROFILE effectsFrame=31 totalCpuMs=9 totalGpuMs=19 cpuGpuAdditive=0 observedQpc=999 qpcHz=1000',
            'VULKAN_EFFECT effectsFrame=31 pass=warm-up cpuMs=9 gpuMs=19 intervals=1',
            'VULKAN_PROFILE effectsFrame=62 totalCpuMs=4 totalGpuMs=8 cpuGpuAdditive=0 observedQpc=1001 qpcHz=1000',
            'VULKAN_EFFECT effectsFrame=62 pass=atmosphere cpuMs=2 gpuMs=6 intervals=1',
            'VULKAN_PROFILE effectsFrame=93 totalCpuMs=3 totalGpuMs=-1 cpuGpuAdditive=0 observedQpc=1005 qpcHz=1000',
            'VULKAN_EFFECT effectsFrame=93 pass=atmosphere cpuMs=1 gpuMs=-1 intervals=1',
            'VULKAN_PROFILE effectsFrame=124 totalCpuMs=2 totalGpuMs=4 cpuGpuAdditive=0 observedQpc=1009 qpcHz=1000',
            'VULKAN_EFFECT effectsFrame=124 pass=bloom cpuMs=2 gpuMs=4 intervals=1',
        ]
        ticks = {'start': 1_000_000_000, 'done': 1_010_000_000}
        result = bench.vulkan_effect_profile(lines, ticks)
        self.assertEqual((result['samples'], result['gpu_samples']), (3, 2))
        self.assertEqual(result['total']['mean_gpu_ms'], 6)
        self.assertEqual(result['passes']['atmosphere']['mean_gpu_ms'], 3)
        self.assertEqual(result['passes']['atmosphere']['mean_cpu_ms'], 1)
        self.assertEqual(result['passes']['atmosphere']['active_samples'], 2)
        self.assertNotIn('warm-up', result['passes'])
        with self.assertRaisesRegex(ValueError, 'GPU timestamps'):
            bench.vulkan_effect_profile(lines[4:6], ticks)

    def test_dxvk_report_uses_live_quality_and_component_switches(self):
        lines = ['BACKEND selected=backend_d3d9.dll runtime=v3.1.1 rules=dxvk BackendPath=backend_d3d9.dll fallback=0',
                 'QUALITY preset=Quality Effects=1(default) GI=1(file) WorldShadows=1(default) ContactAO=1(default)',
                 'D3D9 device wrapped.', 'Effects components tick=30 master=1 GI=OFF shadows=ON fog=ON',
                 'SETTINGS applied device=1 key=ContactAO previous=1 value=0 boundary=after-frame-cleanup']
        observed = {'case': 'x64-dxvk', 'client_bits': 64, 'window_class': 'GxWindowClassD3d', 'd3d9on12_loaded': False}
        result = runtime.evidence(observed, lines, [], [], [], [])
        self.assertEqual(result['dxvk_version'], 'v3.1.1')
        self.assertEqual(result['northlight'], 'effects-enabled')
        self.assertIs(result['effects']['GI'], False)
        self.assertIs(result['effects']['WorldShadows'], True)
        self.assertIs(result['effects']['ContactAO'], False)
        self.assertIs(result['effects']['Weather'], None)

    def test_dxvk_version_ignores_later_driver_messages_and_system_fallback(self):
        driver = ['info:  DXVK: v3.1.1', 'info:  DXVK: Using 32 compiler threads']
        observed = {'case': 'x64-dxvk', 'window_class': 'GxWindowClassD3d'}
        result = runtime.evidence(observed, [], [], [], driver, [])
        self.assertEqual((result['dxvk'], result['dxvk_version']), ('active', 'v3.1.1'))
        selected = ['BACKEND selected=System32/d3d9.dll runtime=non-DXVK rules=native BackendPath=(default) fallback=1']
        result = runtime.evidence(observed, selected, [], [], driver, [])
        self.assertEqual((result['dxvk'], result['dxvk_version']), ('off', None))

    def test_d3d9on12_requires_transfer_evidence_to_report_active(self):
        observed = {'window_class': 'GxWindowClassD3d9Ex', 'd3d9on12_loaded': True}
        lines = ['X64 D3D9 passthrough: required effect capabilities unavailable']
        result = runtime.evidence(observed, lines, [], [], [], [])
        self.assertEqual((result['renderer'], result['d3d9on12'], result['northlight']), ('D3D9Ex', 'loaded', 'passthrough'))
        lines = ['HDR experimental requested=1 active=1 stream=0',
                 'HDR native DXGI Present frame=2 color=scRGB transfer=D3D9On12 GPU']
        result = runtime.evidence(observed, lines, [], [], [], [])
        self.assertEqual((result['presentation'], result['d3d9on12']), ('HDR scRGB', 'active'))

    def test_vulkan_report_prefers_in_game_status_and_preserves_unavailability(self):
        observed = {'window_class': 'GxWindowClassVulkan'}
        gx = ['11/26 10:42:15.103  Northlight Vulkan bloom: active']
        result = runtime.evidence(observed, [], gx, [], [], ['BENCH_EFFECTS active:disabled'])
        self.assertEqual(result['effects'], {'ContactAO': 'active', 'LocalColorBounce': 'active', 'Bloom': 'disabled',
                                            'HorizonHaze': 'unknown'})
        result = runtime.evidence(observed, [], gx, [], [], ['BENCH_EFFECTS active:disabled:active'])
        self.assertEqual(result['effects']['HorizonHaze'], 'active')
        result = runtime.evidence(observed, [], [], [], [], ['BENCH_EFFECTS unavailable:unavailable'])
        self.assertEqual(result['northlight'], 'unavailable')
        self.assertEqual(result['d3d9on12'], 'unknown')

    def test_vulkan_named_effect_witnesses_report_applied_passes(self):
        observed = {'window_class': 'GxWindowClassVulkan'}
        log = ['BENCH_EFFECTS disabled:HDR composition:inactive',
               'BENCH_EFFECTS witness:ProbeGI:waiting for probe worker',
               'BENCH_EFFECTS witness:Atmosphere:imported atmosphere active (froxel history):live',
               'BENCH_EFFECTS witness:WeatherLens:rain active']
        result = runtime.evidence(observed, [], [], [], [], log)
        self.assertEqual(result['northlight'], 'active')
        self.assertEqual(result['effects']['ContactAO'], 'disabled')
        self.assertEqual(result['effects']['Bloom'], 'HDR composition')
        self.assertEqual(result['effects']['ProbeGI'], 'waiting for probe worker')
        self.assertEqual(result['effects']['WeatherLens'], 'rain active')


if __name__ == '__main__':
    unittest.main()
