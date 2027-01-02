#!/usr/bin/env python3
# northlight-test:
"""Check the gameplay benchmark's roster, timing and backend evidence gates."""
from argparse import Namespace
from datetime import datetime, timedelta
import ctypes
from io import StringIO
import json
import math
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import analyze_vulkan_draw_order as draw_order
import analyze_dx9_shader_clock as shader_clock
import benchmark_gameplay as bench
import analyze_mrt_runs
import gameplay_runtime as runtime
import northrend_fixture_server as fixture
import compare_vulkan_haze as haze_parity
import tideglass_receipt

WALK_ROUTE = bench.FIXTURES / 'gi-walk-route.json'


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
    def test_shader_clock_projects_full_width_gpu_ticks_and_rejects_bad_intervals(self):
        gpu_epoch = 1_796_000_000_000_000_000
        rows = [
            f'SCENE_SHADER_CLOCK device=1 gpuTicks={gpu_epoch} qpcTicks=80000000 qpcHz=10000000 maxDeviationNs=1200',
            f'SCENE_SHADER_CLOCK device=1 gpuTicks={gpu_epoch+1000000} qpcTicks=80010000 qpcHz=10000000 maxDeviationNs=1500',
            'SCENE_SHADER_GPU_COVERAGE frame=62 complete=1',
            'SCENE_SHADER_GPU_COVERAGE frame=63 complete=0',
        ]
        for frame, span, frequency, start, cpu in [
                (62, 1, 1000000000, gpu_epoch+300012, 8000100000),
                (62, 2, 1000000000, gpu_epoch-1000, 8000100000),
                (62, 3, 500000000, gpu_epoch+300012, 8000100000),
                (62, 4, 1000000000, gpu_epoch+300012, 8000900000),
                (63, 1, 1000000000, gpu_epoch+300012, 8000100000),
        ]:
            rows.append(f'SCENE_SHADER_SUBMIT frame={frame} span={span} submits=1 ordinal=8 route=native '
                        f'gpuSubmitTicks={start} gpuHz={frequency} physicalMs=0.010032 cpuSubmitStartNs={cpu}')
        report = shader_clock.analyze(rows, 60, 64)
        draw, = report['draws']
        self.assertEqual(draw['start_qpc_ns'], 8000300012)
        self.assertEqual(draw['end_qpc_ns'], 8000310044)
        self.assertEqual(draw['cpu_to_gpu_ns'], 200012)
        self.assertEqual(draw['start_projection_budget_ns'], 1600)
        self.assertEqual(len(report['rejected']), 4)
        self.assertEqual(sum(report['rejected'].values()), 4)
        self.assertEqual(shader_clock.analyze(rows, 62, 64)['draws'], [])
        with self.assertRaisesRegex(ValueError, 'single renderer device'):
            shader_clock.analyze([*rows, 'DEVICE lifetime event=create id=1', 'DEVICE lifetime event=create id=2'])

    def test_shader_clock_checks_anchor_order_and_last_boundary(self):
        first = shader_clock.Anchor(100, 1000, 100)
        last = shader_clock.Anchor(200, 1100, 100)
        with self.assertRaisesRegex(ValueError, 'increase together'):
            shader_clock.Clock(10**9, [last, first])
        clock = shader_clock.Clock(10**9, [first, last])
        self.assertEqual(clock.interval(190, 10**9, 10, 1000)['end_qpc_ns'], 1100)
        with self.assertRaisesRegex(ValueError, 'outside'):
            clock.interval(190, 10**9, 11, 1000)

    def test_evidence_family_accepts_one_or_a_family_list(self):
        self.assertEqual(bench.evidence_family('1'), '1')
        self.assertEqual(bench.evidence_family('aobloom'), 'AoBloom')
        self.assertEqual(bench.evidence_family(' aobloom, FOG '), 'AoBloom,Fog')
        self.assertEqual(bench.evidence_family(' None '), 'none')
        for bad in ('', '0', 'Bogus', 'AoBloom,Bogus', 'AoBloom,', 'none,Fog', 'AoBloom,none'):
            with self.subTest(value=bad), self.assertRaises(bench.argparse.ArgumentTypeError):
                bench.evidence_family(bad)

    def test_evidence_reaches_only_the_layer_runs_that_ask_for_it(self):
        evidence = lambda **options: bench.layer_evidence(Namespace(**{'case': 'x64-vklayer', 'effects': 1, **options}))
        self.assertEqual(evidence(), '1')
        self.assertEqual(evidence(evidence_family='Tideglass'), 'Tideglass')
        self.assertEqual(evidence(effects=None, stock_spell_fog=1), '1')
        for options in (dict(evidence_family='none'), dict(evidence_family='none', stock_spell_fog=1), dict(effects=0),
                        dict(effects=None), dict(case='x64-dxvk'), dict(case='stock-vulkan', evidence_family='Tideglass')):
            with self.subTest(options=options):
                self.assertIsNone(evidence(**options))

    def test_ray_query_choice_reaches_the_layer_with_gi_measurements(self):
        for choice, expected in ((None, {}), ('on', {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '1', 'NORTHLIGHT_VKLAYER_GI_MEASURE': '1'}),
                                 ('off', {'NORTHLIGHT_VKLAYER_GI_RAY_QUERY': '0', 'NORTHLIGHT_VKLAYER_GI_MEASURE': '1'})):
            with self.subTest(choice=choice):
                environment = {}
                bench.layer_environment(environment, Namespace(case='x64-vklayer', effects=None, gi_ray_query=choice))
                self.assertEqual(environment, expected)

    def test_receipt_and_client_environment_agree_on_the_evidence(self):
        for family, expected in (('none', None), ('Tideglass', 'Tideglass'), ('1', '1')):
            with (self.subTest(family=family), TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary,
                  patch.dict(bench.os.environ, {'NORTHLIGHT_VKLAYER_EVIDENCE': '1', 'NORTHLIGHT_SHADOW_STATS': '1'}),
                  patch.object(bench, 'stage'), patch.object(bench, 'write_runtime'), patch.object(bench.live, 'discard_work'),
                  patch.object(bench.live, 'digest', return_value='0' * 64),
                  patch.object(bench.live, 'graphics_profile', side_effect=ValueError('stop before launch')) as profile,
                  patch.object(bench, 'layer_environment', wraps=bench.layer_environment) as environment,
                  patch.object(sys, 'stdout', new_callable=StringIO)):
                root = Path(temporary)
                graphics = root / 'graphics.wtf'
                graphics.write_text('SET extShadowQuality "5"\n')
                args = Namespace(case='x64-vklayer', output=root / 'run', resolution='1280x720', msaa=1, locale='enGB',
                                 desktop='interactive', render_profile=False, effects=1, evidence_family=family,
                                 keep_client=True, d3d11_direct_composite=None, dxvk_adapter=None, validation=False,
                                 vulkan_shaders=root, graphics=graphics, client=root, maximize=False)

                def stage(_, scene, client, report):
                    report['runtime_sha256'] = {}
                bench.stage.side_effect = stage
                args.shadow_stats = family == 'Tideglass'
                report = bench.attempt(args, 'ratchet')
                self.assertEqual(report['error'], 'stop before launch')
                self.assertEqual(report['evidence_family'], expected)
                self.assertEqual(json.loads((root / 'run/x64-vklayer/ratchet/result.json').read_text())['evidence_family'], expected)
                env, = (call.args[0] for call in environment.call_args_list)
                self.assertEqual(env.get('NORTHLIGHT_VKLAYER_EVIDENCE'), expected)
                self.assertEqual(report['shadow_stats_requested'], args.shadow_stats)
                self.assertEqual(env.get('NORTHLIGHT_SHADOW_STATS'), '1' if args.shadow_stats else None)
                self.assertIn('SET extShadowQuality "0"', profile.call_args.args[0])
                self.assertNotIn('SET extShadowQuality "5"', profile.call_args.args[0])

    def test_launched_client_must_match_the_installed_executable(self):
        with (TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary, patch.object(bench.live, 'stage_pe'),
              patch.object(bench.live, 'copies', return_value=[Path('WowClient64.exe')])):
            root = Path(temporary)
            source = root / 'source'
            source.mkdir()
            (source / 'WowClient64.exe').write_bytes(b'installed client')
            args = Namespace(case='stock-vulkan', client=source, data=source / 'Data', runtime=None)
            report = {'runtime': {}}
            bench.stage(args, 'ratchet', root / 'client', report)
            installed = bench.live.digest(source / 'WowClient64.exe')
            self.assertEqual(report['client_sha256'], {'installed': installed})
            launched = root / 'client/WowClient64.exe'
            bench.verify_launched_client(launched, report)
            self.assertEqual(report['client_sha256'], {'installed': installed, 'launched': installed})
            launched.write_bytes(b'another client')
            with self.assertRaisesRegex(ValueError, 'WowClient64.exe differs from the installed executable'):
                bench.verify_launched_client(launched, report)
            self.assertEqual(report['client_sha256']['launched'], bench.live.digest(launched))

    def test_mrt_census_counts_only_consecutive_draws_and_requires_frame_trailers(self):
        def draw(ordinal, gap=0, fused=1, same=1, start=0):
            return f'D,64,{ordinal},{gap:x},a,b,4,0,0,3,{start},1,{fused},{same},100\n'
        with TemporaryDirectory() as temp:
            path = Path(temp) / 'mrt.csv'
            rows = draw(1, same=0) + draw(2, gap=1) + draw(3, gap=4) + draw(4, start=3) + draw(5, fused=0) + draw(6)
            path.write_text(rows + 'E,64,6\n')
            frame = analyze_mrt_runs.analyze(path, 64, 64)[64]
            self.assertEqual(frame['indexed'], 6)
            self.assertEqual(frame['neighbors'], dict(adjacent=4, no_commands=3, pose_only=1,
                                                       same_range=2, touches_material_mrt=4, second_draw_ns=400))
            mixed = [draw(1), draw(2, gap=3), draw(3, gap=512), draw(4).replace(',a,b,', ',0,b,')]
            self.assertEqual(analyze_mrt_runs.indexed_neighbors([r.split(',') for r in mixed]),
                             dict(adjacent=1, fixed_registers=1, same_range=1, second_draw_ns=100,
                                  touches_material_mrt=1))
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

    def test_westfall_uses_512_creatures_with_eight_shared_templates(self):
        import forever_m2_fixture as forever
        with TemporaryDirectory() as folder, patch.object(forever, 'terrain_height', return_value=37.4):
            path = Path(folder) / 'scene.json'
            _, manifest = forever.build_scene(None, 512)
            path.write_text(json.dumps(manifest), encoding='ascii')
            scene = forever.WestfallCrowd(path)
        self.assertEqual(scene.observer, tuple(manifest['observer']))
        self.assertEqual(scene.count, 512)
        self.assertEqual(sorted(scene.templates.values()), sorted(forever.MODELS))
        self.assertEqual(sum(struct.unpack_from('<I', packet)[0] for packet in scene.packets), 512)
        # Compare every position, orientation and weapon. The high GUID and
        # type ID distinguish creatures from the normal equipped player fixture.
        blocks = []
        for i, (_, entry, display, *position) in enumerate(manifest['actors']):
            guid = (0xf130 << 48) | (entry << 24) | (i + 1)
            actor = dict(display=display, item=manifest['weapons'][display], scale=1.)
            block = bench.stress_route.creature_block(entry, guid, position, actor)
            self.assertTrue(block.startswith(b'\x03' + fixture.packed_guid(guid) + b'\x03'))
            blocks.append(block)
        self.assertEqual(b''.join(p[4:] for p in scene.packets), b''.join(blocks))
        queries = [f'NPC_TEMPLATE entry={e}' for e in reversed(scene.templates)]
        lines = [scene.stamp, *queries, *events('crowd512')[1:]]
        info, _ = bench.read_timing(lines, 'crowd512', westfall=scene)
        self.assertEqual((info['actors_spawned'], info['npc_templates_queried']), (512, 8))
        self.assertEqual(info['scene_variant'], 'westfall-npcs')
        self.assertNotIn('actors_queried', info)
        for invalid in (events('crowd512'), lines[:1] + lines[2:],
                        lines[:2] + lines[1:], [scene.stamp + '0', *lines[1:]], lines[:1] + lines[2:] + [lines[1]]):
            with self.assertRaises(ValueError):
                bench.read_timing(invalid, 'crowd512', westfall=scene)
        with self.assertRaises(ValueError):
            bench.read_timing(lines, 'crowd512')

    def test_westfall_rejects_modified_rosters(self):
        import forever_m2_fixture as forever
        with TemporaryDirectory() as folder, patch.object(forever, 'terrain_height', return_value=37.4):
            path = Path(folder) / 'scene.json'
            _, manifest = forever.build_scene(None, 512)
            data = json.dumps(manifest)
            for key, index, value in (('observer', 0, 0), ('observer', 2, math.inf),
                                      ('weapons', str(forever.MODELS[0]), 1), ('display_ids', 0, 0)):
                invalid = json.loads(data)
                invalid[key][index] = value
                path.write_text(json.dumps(invalid), encoding='ascii')
                with self.assertRaises(ValueError):
                    forever.WestfallCrowd(path)
            for index in range(7):
                invalid = json.loads(data)
                invalid['actors'][-1][index] = math.nan if index >= 3 else 0
                path.write_text(json.dumps(invalid), encoding='ascii')
                with self.assertRaises(ValueError):
                    forever.WestfallCrowd(path)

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

    def test_throne_faces_the_dais_with_the_roster_outside_the_keep(self):
        scene, count = bench.SCENES['throne']
        self.assertEqual(fixture.map_for(scene), (0, 1519, 'Azeroth'))
        x, y, z, angle = fixture.spawn_for(scene)
        self.assertEqual((x, y, z, angle), (-8455.0, 349.5, 124.0, 5.32))
        self.assertEqual(f'{int(32 - y / (1600 / 3))}_{int(32 - x / (1600 / 3))}', fixture.THRONE_TILE)
        self.assertNotIn('throne', bench.ROTATING_SCENES)
        for _, (px, py, _, _), _, _ in fixture.scene_roster(scene, count).values():
            self.assertGreater(math.hypot(px - x, py - y), 400)

    def test_goldshire_inn_spawns_indoors_with_the_roster_outside_the_inn(self):
        scene, count = bench.SCENES['goldshire_inn']
        self.assertEqual(fixture.map_for(scene), (0, 12, 'Azeroth'))
        x, y, z, angle = fixture.spawn_for(scene)
        self.assertEqual((x, y, z, angle), (-9470.717, 34.201702, 56.96626, 5.1194916))
        self.assertEqual(f'{int(32 - y / (1600 / 3))}_{int(32 - x / (1600 / 3))}', fixture.GOLDSHIRE_INN_TILE)
        self.assertNotIn('goldshire_inn', bench.ROTATING_SCENES)
        for _, (px, py, _, _), _, _ in fixture.scene_roster(scene, count).values():
            self.assertGreater(math.hypot(px - x, py - y), 45)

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
            args.dxvk2 = True
            args.dxvk_hdr = True
            client = root / 'version2'
            bench.stage(args, 'crowd8', client, {'runtime': {}})
            self.assertIn('Backend=dxvk2\n', (client / 'northlight-renderer.ini').read_text())
            self.assertIn('ExperimentalHDR=1\n', (client / 'northlight-renderer.ini').read_text())

    def test_dxvk_hdr_requires_active_renderer_and_final_scrgb_swapchain(self):
        prefix = ('D3D9 device wrapped.\nQUALITY preset=Quality Effects=1(file)\n'
                  'CSTREAM active gameTid=1 frameSkip=0 occlusionLocal=1\n'
                  'BACKEND selected=backend_d3d9.dll runtime=v3.2 rules=dxvk fallback=0\n')
        header = 'info:  Presenter: Actual swapchain properties:\n'
        surface = (header + 'info:    Format:          VK_FORMAT_R16G16B16A16_SFLOAT\n'
                   'info:    Color space:     VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT\n')
        with TemporaryDirectory() as temporary, patch.object(bench.live, 'dxvk_adapter', return_value='test'):
            output = Path(temporary)
            log = output / bench.live.LOG
            swap = output / 'Wow_d3d9.log'
            args = Namespace(case='x86-dxvk', effects=1, dxvk_hdr=True, dxvk_adapter=None)
            swap.write_text(surface)
            log.write_text(prefix)
            with self.assertRaisesRegex(ValueError, 'DXVK HDR'):
                bench.backend_evidence(args, output)
            log.write_text(prefix + 'HDR experimental requested=1 active=1 stream=1\n')
            self.assertEqual(bench.backend_evidence(args, output)['hdr_output'], 'FP16 scRGB')
            args.require_hdr = True
            with self.assertRaisesRegex(ValueError, 'FP16 game scene'):
                bench.backend_evidence(args, output)
            storage = 'HDR native scene storage=encoded-fp16 msaa=0 lockable=1 swap=1\n'
            with log.open('a') as stream:
                stream.write(storage + 'HDR boundary sceneFormat=113\n')
            self.assertTrue(bench.backend_evidence(args, output)['hdr_scene_fp16'])
            with log.open('a') as stream:
                stream.write(storage + 'HDR boundary sceneFormat=21\n')
            with self.assertRaisesRegex(ValueError, 'FP16 game scene'):
                bench.backend_evidence(args, output)
            args.require_hdr = False
            swap.write_text(surface[len(header):])
            with self.assertRaisesRegex(ValueError, 'scRGB'):
                bench.backend_evidence(args, output)
            swap.write_text(surface + header + 'info:    Format: VK_FORMAT_B8G8R8A8_UNORM\n')
            with self.assertRaisesRegex(ValueError, 'scRGB'):
                bench.backend_evidence(args, output)
            args.dxvk_hdr = False
            with self.assertRaisesRegex(ValueError, 'DXVK SDR'):
                bench.backend_evidence(args, output)

    def test_dxvk2_requires_a_matching_runtime_and_rules(self):
        prefix = 'D3D9 device wrapped.\nQUALITY preset=Quality Effects=1(file)\nCSTREAM active gameTid=1 frameSkip=0 occlusionLocal=1\n'
        with TemporaryDirectory() as temporary, patch.object(bench.live, 'dxvk_adapter', return_value='test'):
            output = Path(temporary)
            log = output / bench.live.LOG
            args = Namespace(case='x64-dxvk', effects=1, dxvk2=True, dxvk_adapter=None)
            for value in ('v2.7.1 rules=dxvk', 'v3.2 rules=dxvk2', 'v2.7.1 rules=dxvk2'):
                log.write_text(prefix + f'BACKEND selected=backend_d3d9.dll runtime={value} fallback=0\n')
                if value == 'v2.7.1 rules=dxvk2':
                    self.assertTrue(bench.backend_evidence(args, output)['renderer_active'])
                else:
                    with self.assertRaisesRegex(ValueError, 'DXVK'):
                        bench.backend_evidence(args, output)

    def test_no_backend_stages_a_legacy_build_catalog(self):
        with (TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary,
              patch.object(bench.live, 'stage_pe'), patch.object(bench.live, 'link_asset')):
            root = Path(temporary)
            runtime = root / 'runtime'
            runtime.mkdir()
            cache = root / 'world-cache/Northrend'
            cache.mkdir(parents=True)
            (cache / '0_0.fg3').write_bytes(b'FGS3' + bytes(8))
            for name in ('Wow.exe', 'WowClient64.exe', 'WardenWorker32.exe'):
                (root / name).touch()
            for name in ('d3d9.dll', 'northlight-assets.bin'):
                (runtime / name).touch()
            catalog = runtime / 'northlight-client-builds.json'
            (root / catalog.name).write_bytes(b'installed')
            for case, supplied in (('x64-dxvk', False), ('x64-native', False), ('x64-dxvk', True),
                                   ('x64-native', True), ('x86-native', True), ('x86-dxvk', True)):
                if supplied:
                    catalog.write_bytes(b'{"builds": {}}')
                client = root / f'{case}-{supplied}'
                args = Namespace(case=case, client=root, data=root / 'Data', runtime=runtime,
                                 backend=runtime / 'd3d9.dll', render_profile=False)
                receipt = {'runtime': {}}
                bench.stage(args, 'crowd8', client, receipt)
                self.assertFalse((client / catalog.name).exists())
                self.assertNotIn(catalog.name, receipt['runtime_sha256'])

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

    def test_instancing_overrides_require_a_profiled_dxvk_case(self):
        for case, extra in (('x86-dxvk', ['--normal-palette', '0']), ('x64-dxvk', ['--dxvk-instancing']),
                            ('stock-x86', ['--render-profile', '--dxvk-instancing'])):
            argv = ['benchmark_gameplay.py', '--case', case, '--output', 'unused', *extra]
            with (self.subTest(case=case), patch.object(sys, 'argv', argv),
                  patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                with self.assertRaises(SystemExit) as error:
                    bench.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn('require --render-profile on an x86-dxvk or x64-dxvk case', stderr.getvalue())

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

    def test_native_private_route_requires_hidden_hal_and_every_frame(self):
        lines = ['D3D9 device wrapped.', 'QUALITY preset=Quality Effects=1(file)',
                 'BACKEND selected=system runtime=non-DXVK rules=native BackendPath=(default) fallback=0',
                 'CSTREAM active gameTid=1 frameSkip=0 occlusionLocal=1',
                 'OFFSCREEN private client hidden HAL host ready=1']
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            log = output / bench.live.LOG
            for case in ('x86-native', 'x64-native'):
                args = Namespace(case=case, desktop='private', effects=1)
                log.write_text('\n'.join(lines) + '\n', encoding='ascii')
                self.assertEqual(bench.backend_evidence(args, output)['backend'], lines[2])
                for missing in lines:
                    with self.subTest(case=case, missing=missing):
                        log.write_text('\n'.join(line for line in lines if line != missing) + '\n', encoding='ascii')
                        with self.assertRaises(ValueError):
                            bench.backend_evidence(args, output)

    def test_x64_effects_reject_a_renderer_disabled_after_wrapping(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            startup = 'D3D9 device wrapped.\nQUALITY preset=Quality Effects=1(file)\n'
            for case in ('x64-native', 'x64-dxvk'):
                for failure in ('DISABLED: native depth snapshot failed HRESULT=0x8876086c',
                                'WORLD DISABLED: shadow map HRESULT=8876086c'):
                    with self.subTest(case=case, failure=failure):
                        (output / bench.live.LOG).write_text(startup + failure + '\n', encoding='ascii')
                        with self.assertRaisesRegex(ValueError, failure):
                            bench.backend_evidence(Namespace(case=case, effects=1), output)

    def test_x64_d3d9_water_scenes_require_the_adapter_core_and_liquid(self):
        startup = ['D3D9 device wrapped.', 'QUALITY preset=Quality Effects=1(file)',
                   'BACKEND selected=backend_d3d9.dll runtime=v3.2 rules=dxvk fallback=0',
                   'CSTREAM active gameTid=1 frameSkip=0 occlusionLocal=1']
        adapter = ['TIDEGLASS x64 layout preflight cpuMs=1.250', 'TIDEGLASS cooperative integration active.']
        core = '08:49:41.306 [info] Tideglass 0.2.0; cooperative core started; settings in C:\\run\\client\\\n'
        surface = 'TIDEGLASS x64 water surface shaded frame=9 hdr=0 stream=1'
        underwater = 'TIDEGLASS x64 underwater view drawn frame=9 hdr=0 stream=1'
        magma = 'TIDEGLASS x64 magma surface captured frame=9 hdr=0 stream=1'
        slime = 'TIDEGLASS x64 slime surface captured frame=9 hdr=0 stream=1'
        with TemporaryDirectory() as temporary, patch.object(bench.live, 'dxvk_adapter', return_value='test'):
            output = Path(temporary)
            args = Namespace(case='x64-dxvk', effects=1, dxvk_adapter=None)

            def check(scene, lines, core_log=core):
                (output / bench.live.LOG).write_text('\n'.join(startup + lines) + '\n', encoding='ascii')
                (output / 'water-core.log').write_text(core_log, encoding='ascii')
                return bench.backend_evidence(args, output, scene)
            for scene, witness in (('ratchet', surface), ('harbour', surface), ('underwater', underwater),
                                   ('sewers', underwater), ('magma', magma), ('undercity', slime)):
                with self.subTest(scene=scene):
                    self.assertEqual(check(scene, adapter + [witness])['tideglass_witness'], witness)
                    with self.assertRaisesRegex(ValueError, f'did not draw the liquid of {scene}'):
                        check(scene, adapter + ['TIDEGLASS x64 transports layout=0x7 ships=0'])
                    for missing in adapter:
                        with self.assertRaisesRegex(ValueError, 'x64 water adapter'):
                            check(scene, [line for line in adapter if line != missing] + [witness])
                    with self.assertRaisesRegex(ValueError, 'water-core.dll did not start'):
                        check(scene, adapter + [witness], '')
            self.assertNotIn('tideglass_witness', check('crowd8', [], ''))
            args.effects = None
            self.assertNotIn('tideglass_witness', check('harbour', [], ''))

    def test_orc_menu_requires_visible_hdr_backdrop_and_preserved_coverage(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest('NumPy is required for raw D3D11 frame verification')
        from d3d11_frame_image import verify_menu

        with TemporaryDirectory() as root:
            directory = Path(root)
            image = np.ones((90, 160, 4), dtype='<f2')
            image[:, :, 0] = 2.0

            def write(name):
                (directory / f'menu-{name}.frame').write_bytes(struct.pack('<3I', 160, 90, 10) + image.tobytes())

            write('scene')
            write('present')
            self.assertEqual(verify_menu(directory, 'orc', True)['banner_opaque_fraction'], 1.0)
            image[47:60, 113:130, 3] = 0.5
            write('present')
            with self.assertRaisesRegex(ValueError, 'changed alpha'):
                verify_menu(directory, 'orc', True)
            write('scene')
            with self.assertRaisesRegex(ValueError, 'opaque coverage'):
                verify_menu(directory, 'orc', True)
            image[:, :, 3] = 1
            image[10:80, 20:140, :3] = 0
            write('scene')
            write('present')
            with self.assertRaisesRegex(ValueError, 'Missing character'):
                verify_menu(directory, 'orc', True)

    def test_staged_hdr_settings_and_classic_private_transfer(self):
        old = '[Renderer]\nHDRPaperWhite=160\nExperimentalHDR=0\n[Other]\nExperimentalHDR=0\n'
        new = bench.renderer_output_profile(old, True)
        self.assertIn('HDRPaperWhite=160', new)
        self.assertIn('ExperimentalHDR=1', new)
        self.assertIn('[Other]\nExperimentalHDR=0', new)
        self.assertEqual(bench.renderer_output_profile(new, True), new)
        self.assertNotIn('ExperimentalHDR=1', bench.renderer_output_profile(new, False))
        with TemporaryDirectory() as temporary:
            output = Path(temporary)
            log = output / bench.live.LOG
            base = ('D3D9 device wrapped.\nHDR experimental requested=1 active=1 mode=HDR10\n'
                    'BACKEND selected=system runtime=non-DXVK rules=native test fallback=0\n'
                    'CSTREAM active test frameSkip=0 framesAhead=1\n'
                    'OFFSCREEN private client hidden HAL host ready=1\n'
                    'HDR native scene storage=encoded-fp16 msaa=0\nHDR boundary sceneFormat=113\n')
            args = Namespace(case='x64-native', require_hdr=True, desktop='private')
            log.write_text(base, encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'classic system'):
                bench.backend_evidence(args, output)
            log.write_text(base + 'HDR native DXGI Occluded frame=1 color=HDR10 transfer=D3D9 CPU readback\n')
            evidence = bench.backend_evidence(args, output)
            self.assertTrue(evidence['hdr_scene_fp16'])
            self.assertIsNone(evidence['hdr_present'])
            self.assertIn('Occluded', evidence['hdr_occluded'])
            args.desktop = 'foreground'
            with self.assertRaisesRegex(ValueError, 'classic system'):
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

    def test_stock_x86_can_use_direct_dxvk_without_the_installed_proxy(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary, patch.object(bench.live, 'stage_pe'):
            root = Path(temporary)
            (root / 'Wow.exe').touch()
            (root / 'd3d9.dll').write_bytes(b'installed proxy')
            direct = root / 'dxvk_d3d9.dll'
            direct.write_bytes(b'direct dxvk')
            for backend in (None, direct):
                client = root / ('direct' if backend else 'system')
                args = Namespace(case='stock-x86', client=root, data=root / 'Data', runtime=None, backend=backend)
                receipt = {'runtime': {}}
                bench.stage(args, 'crowd512', client, receipt)
                self.assertFalse((client / 'backend_d3d9.dll').exists())
                self.assertFalse((client / 'northlight-renderer.ini').exists())
                self.assertEqual((client / 'd3d9.dll').exists(), bool(backend))
                if backend:
                    self.assertEqual((client / 'd3d9.dll').read_bytes(), direct.read_bytes())
                    self.assertEqual(receipt['runtime_sha256']['d3d9.dll'], bench.live.digest(direct))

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
            args.horizon_haze = 100
            fixture_log = output / 'server.log'
            fixture_log.write_text('BENCH_EFFECTS active:active:active\n'
                                   'BENCH_EFFECTS active:active:imported atmosphere active\n', encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'imported atmosphere active'):
                bench.backend_evidence(args, output)
            fixture_log.write_text('BENCH_EFFECTS active:active:active\n', encoding='ascii')
            self.assertTrue(bench.backend_evidence(args, output)['horizon_haze'])
            args.horizon_haze = 0
            with self.assertRaisesRegex(ValueError, 'expected disabled'):
                bench.backend_evidence(args, output)
            fixture_log.write_text('BENCH_EFFECTS active:active:disabled\n', encoding='ascii')
            self.assertFalse(bench.backend_evidence(args, output)['horizon_haze'])
            hdr = Namespace(case='native-vulkan-hdr')
            with self.assertRaisesRegex(ValueError, 'HDR scRGB'):
                bench.backend_evidence(hdr, output)
            hdr_startup = startup.replace('B8G8R8A8_UNORM / SRGB_NONLINEAR',
                                          'R16G16B16A16_SFLOAT / EXTENDED_SRGB_LINEAR')
            log.write_text(hdr_startup + submission + '\n', encoding='ascii')
            self.assertEqual(bench.backend_evidence(hdr, output)['swapchain'], hdr_startup.splitlines()[0])

    def test_vulkan_capture_order_uses_executes_and_stays_conservative(self):
        setup = [
            'PIPELINE 10 layout=2 rp=a/0 depth=1/1/op3 stencil=0 blend0=0(0,0,0/0,0,0 wf) attachments=1 flags=0 dyn=0,1',
            'PIPELINE 11 layout=2 rp=a/0 depth=1/0/op3 stencil=0 blend0=1(6,7,0/6,7,0 wf) attachments=1 flags=0 dyn=0,1',
            'PIPELINE 12 layout=2 rp=a/0 depth=1/1/op3 stencil=0 blend0=0(0,0,0/0,0,0 wf) attachments=1 flags=0 dyn=1000267007',
            'SUBMIT queue=d batches=1 fence=f present=25',
            '  cb ae (6 commands; constants read at submit)',
            '    BEGIN_PASS rp=a fb=b area=0,0 1280x720 clears=2 subpasses=1 sp0(color=1 depth=1 resolve=0)',
        ]
        mixed = [
            '  secondary cb e1 (4 commands; constants read at submit)',
            '    PIPELINE 11 point=0 [model]',
            '    DRAW_INDEXED indices=4 class=model',
            '    PIPELINE 10 point=0 [model]',
            '    DRAW_INDEXED_INDIRECT_COUNT max=4 class=model',
        ]
        untrusted = [
            '  secondary cb e2 (6 commands; constants read at submit)',
            '    PIPELINE 10 point=0 [missing]',
            '    DRAW_INDEXED indices=4 class=fixedfunction',
            '    PIPELINE 12 point=0 [model]',
            '    DRAW_INDEXED indices=4 class=model',
            '    PIPELINE 11 point=0 [weather]',
            '    DRAW vertices=4 class=weather HIDDEN',
        ]
        execution = ['    EXECUTE 1: e1', '    EXECUTE 1: e2', '    END_PASS']
        row, = draw_order.analyze(setup + execution + untrusted + mixed)
        self.assertEqual(row['order'], 'interleaved')
        self.assertEqual(row['first_transparent']['secondary_index'], 0)
        self.assertEqual(row['last_opaque']['draw_index'], 1)
        self.assertEqual(row['secondaries'][1]['counts'], {'untrusted': 2, 'hidden': 1})
        self.assertIsNone(row['candidate_after_secondary'])

        opaque = mixed[:1] + mixed[3:]
        transparent = [mixed[0].replace('e1', 'e2'), *mixed[1:3]]
        row, = draw_order.analyze(setup + execution + transparent + opaque)
        self.assertEqual(row['order'], 'ordered_at_secondary_boundary')
        self.assertEqual(row['candidate_after_secondary'], 0)
        row, = draw_order.analyze(setup + execution + opaque)
        self.assertTrue(row['untrusted'])
        self.assertIsNone(row['candidate_after_secondary'])
        with self.assertRaisesRegex(ValueError, 'incomplete EXECUTE list'):
            draw_order.analyze(setup + ['    EXECUTE 2: e1', '    END_PASS'] + opaque)

    def test_vulkan_capture_order_reads_the_depth_state_of_effect_copies(self):
        client = '0,1,3,4,1000267000,1000267006,1000267007,1000267008,1000267002'
        copied = '0,1,3,4,1000267000,1000267002'
        setup = [
            f'PIPELINE 10 layout=2 rp=a/0 depth=-1/-1/op-1 stencil=-1 blend0=0(0,0,0/0,0,0 wf) attachments=1 flags=0 dyn={client} dyndepth=7',
            f'PIPELINE 11 layout=2 rp=a/0 depth=-1/-1/op-1 stencil=-1 blend0=1(6,7,0/6,7,0 wf) attachments=1 flags=0 dyn={client} dyndepth=7',
            f'PIPELINE 20 layout=2 rp=a/0 depth=1/1/op3 stencil=0 blend0=0(0,0,0/0,0,0 wf) attachments=1 flags=0 dyn={copied} dyndepth=0',
            f'PIPELINE 21 layout=2 rp=a/0 depth=1/0/op3 stencil=0 blend0=1(6,7,0/6,7,0 wf) attachments=1 flags=0 dyn={copied} dyndepth=0',
            'SUBMIT queue=d batches=1 fence=f present=25',
            '  cb ae (6 commands; constants read at submit)',
            '    BEGIN_PASS rp=a fb=b area=0,0 1280x720 clears=2 subpasses=1 sp0(color=1 depth=1 resolve=0)',
            '    EXECUTE 1: e1', '    END_PASS',
            '  secondary cb e1 (6 commands; constants read at submit)',
        ]
        opaque = ['    PIPELINE 10 point=0 [model]', '    PIPELINE 20 (dyndepth of 10 key=1/1/op3/bounds0/stencil0)',
                  '    DRAW_INDEXED indices=4 class=model']
        transparent = ['    PIPELINE 11 point=0 [particle]', '    PIPELINE 21 (dyndepth of 11 key=1/0/op3/bounds0/stencil0)',
                       '    DRAW_INDEXED indices=4 class=particle']
        row, = draw_order.analyze(setup + opaque + transparent)
        self.assertEqual(row['order'], 'ordered_within_secondary')
        self.assertEqual(row['secondaries'][0]['counts'], {'opaque': 1, 'transparent': 1})
        # The second draw has no copy of its own.
        row, = draw_order.analyze(setup + opaque + opaque[-1:])
        self.assertEqual(row['secondaries'][0]['counts'], {'opaque': 1, 'untrusted': 1})

    def test_paired_vulkan_haze_requires_matching_inputs_and_four_effect_witnesses(self):
        from PIL import Image

        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            paths = []
            for case, (game, key, filename) in haze_parity.BACKENDS.items():
                for enabled in (False, True):
                    folder = root / f'{case}-{enabled}'
                    folder.mkdir()
                    image = folder / filename
                    Image.new('RGB', (4, 3), (30 if enabled else 0, 0, 0)).save(image)
                    state = ('active' if enabled else 'disabled') if case == 'native-vulkan' else enabled
                    profile = 'northlight-quality.ini' if case == 'native-vulkan' else 'northlight/northlight.debug.ini'
                    report = dict.fromkeys(haze_parity.SCENE_KEYS, 'matching')
                    report.update(status='PASS', case=case, resolution='4x3', graphics_sha256='0' * 64,
                                  effects_requested=None, horizon_haze_requested=50 if enabled else 0,
                                  render_profile_requested=False,
                                  runtime=dict(case=case, client_executable=game, renderer='Vulkan', presentation='SDR',
                                               effects={'HorizonHaze': state}),
                                  backend=dict(horizon_haze=enabled, layer_loaded=case == 'x64-vklayer'),
                                  runtime_sha256={game: '0' * 64, 'Vulkan manifest.txt': '1' * 64,
                                                  profile: ('2' if enabled else '3') * 64},
                                  frame_images={key: dict(file=filename, sha256=haze_parity.digest(image), width=4, height=3)})
                    if case == 'x64-vklayer':
                        report['runtime_sha256']['northlight/northlight.vulkan.dll'] = '4' * 64
                    path = folder / 'result.json'
                    path.write_text(json.dumps(report), encoding='utf-8')
                    paths.append(path)
            self.assertEqual(haze_parity.verify(paths)['enabled_strength'], 50)
            report['backend']['horizon_haze'] = None
            path.write_text(json.dumps(report), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'does not prove isolated Horizon Haze'):
                haze_parity.verify(paths)
            report['backend']['horizon_haze'] = True
            report['runtime_sha256']['Vulkan manifest.txt'] = '5' * 64
            path.write_text(json.dumps(report), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'must differ only'):
                haze_parity.verify(paths)
            report['runtime_sha256']['Vulkan manifest.txt'] = '1' * 64
            path.write_text(json.dumps(report), encoding='utf-8')
            image.write_bytes(b'changed after the run')
            with self.assertRaisesRegex(ValueError, 'mismatched world.bmp hash'):
                haze_parity.verify(paths)

    def test_stock_and_vklayer_stage_distinct_payloads(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary, patch.object(bench.live, 'stage_pe'):
            root = Path(temporary)
            source, package = root / 'source', root / 'package'
            source.mkdir()
            (source / 'WowClient64.exe').touch()
            (source / 'version.dll').write_bytes(b'installed')
            liquid_archive = 'northlight-liquids-d3d11.bin'
            (source / liquid_archive).write_bytes(b'installed-liquid-data')
            for relative in bench.VKLAYER_FILES:
                (package / relative).parent.mkdir(exist_ok=True, parents=True)
                (package / relative).write_bytes(b'packaged')
            aurora_asset = 'northlight/aurora-mask.blp'
            (package / aurora_asset).write_bytes(b'private-aurora-asset')
            quality = 'northlight-quality.ini'
            (package / quality).write_text('[Quality]\nEffects=1\nHorizonHaze=30\n', encoding='ascii')
            for name in ('shot.bmp', 'shot.request', 'northlight.vulkan.log'):
                (package / 'northlight' / name).touch()
            for case in ('stock-vulkan', 'x64-vklayer'):
                client = root / case
                args = Namespace(case=case, client=source, data=source / 'Data', runtime=package,
                                 capture_frame=case == 'x64-vklayer')
                receipt = {'runtime': {}}
                bench.stage(args, 'ratchet', client, receipt)
                scene = (client / 'Interface/AddOns' / bench.ADDON / 'Scene.lua').read_text()
                self.assertIn(f'NorthlightBenchmarkScreenshot = {str(args.capture_frame).lower()}', scene)
                for relative in bench.VKLAYER_FILES:
                    if case == 'stock-vulkan':
                        self.assertFalse((client / relative).exists())
                    else:
                        self.assertEqual((client / relative).read_bytes(), b'packaged')
                self.assertFalse((client / 'northlight/shot.bmp').exists())
                self.assertFalse((client / 'northlight/northlight.vulkan.log').exists())
                if case == 'x64-vklayer':
                    self.assertEqual(receipt['runtime_sha256'][liquid_archive], bench.live.digest(source / liquid_archive))
                    self.assertEqual((client / liquid_archive).read_bytes(), b'installed-liquid-data')
                    self.assertEqual(receipt['runtime_sha256'][aurora_asset], bench.live.digest(package / aurora_asset))
                    self.assertEqual((client / aurora_asset).read_bytes(), b'private-aurora-asset')
                    self.assertEqual(receipt['runtime_sha256'][quality], bench.live.digest(package / quality))
                else:
                    self.assertFalse((client / liquid_archive).exists())
                    self.assertFalse((client / aurora_asset).exists())
                    self.assertFalse((client / quality).exists())
            (package / aurora_asset).unlink()
            args.locale = 'enGB'
            for ready in (True, False):
                client = root / f'layer-aurora-{ready}'
                receipt = {'runtime': {}}
                with patch('renderer.aurora_mask_art.read', return_value=b'local-mask',
                           side_effect=None if ready else ValueError('Custom mask')) as fetch:
                    bench.stage(args, 'aurora', client, receipt)
                fetch.assert_called_once_with(client, 'enGB')
                if ready:
                    self.assertEqual((client / aurora_asset).read_bytes(), b'local-mask')
                    self.assertEqual(receipt['runtime_sha256'][aurora_asset], bench.live.digest(client / aurora_asset))
                else:
                    self.assertFalse((client / aurora_asset).exists())
                    self.assertEqual(receipt['aurora_mask_unavailable'], 'Custom mask')
            profile = Path('northlight/northlight.debug.ini')
            (package / profile).write_text('radius = 3\nstrength = 21\nhaze = 7\ndebug = 2\nhide = model\n')
            args.horizon_haze = 100
            client = root / 'layer-shared-haze'
            receipt = {'runtime': {}}
            bench.stage(args, 'ratchet', client, receipt)
            self.assertEqual((client / profile).read_bytes(), (package / profile).read_bytes())
            self.assertEqual((client / quality).read_text().split(), ['[Quality]', 'WorldFog=1', 'HorizonHaze=100', 'Effects=1'])
            self.assertEqual(receipt['runtime_sha256'][quality], bench.live.digest(client / quality))
            self.assertIn('HorizonHaze=30', (package / quality).read_text())
            (package / quality).unlink()
            client = root / 'layer-haze'
            receipt = {'runtime': {}}
            bench.stage(args, 'ratchet', client, receipt)
            self.assertEqual((client / profile).read_bytes(), (package / profile).read_bytes())
            self.assertTrue({'WorldFog=1', 'HorizonHaze=100'} <= set((client / quality).read_text().split()))
            self.assertEqual(receipt['runtime_sha256'][quality], bench.live.digest(client / quality))
            args.horizon_haze = None
            with (package / profile).open('a', encoding='utf-8') as stream:
                stream.write('CatalogueLamps = 1\nProbeGi = 1\nActorshadows = 1\n'
                             'tideglassmagmaglow = 1\ntideglassmagmabracket = 1\nequipmentfog = 1\n')
            for effects in (0, 1):
                client = root / f'layer-{effects}'
                args.effects = effects
                receipt = {'runtime': {}}
                bench.stage(args, 'ratchet', client, receipt)
                staged = (client / profile).read_text()
                # northlight.debug.ini keeps its other lines and gets only the diagnostics; effects live in the shared quality file.
                self.assertTrue(staged.rstrip().endswith('debug = 0\nhide = none'))
                self.assertNotIn('strength = 100', staged)
                self.assertIn(f'Effects={effects}', (client / quality).read_text().split())
                self.assertEqual(receipt['runtime_sha256'][profile.as_posix()], bench.live.digest(client / profile))
            self.assertIn('strength = 21', (package / profile).read_text())
            (package / quality).write_text('[Quality]\nEffects=1\nWorldFog=1\n')
            args.effects = 0
            client = root / 'layer-shared-effects-off'
            receipt = {'runtime': {}}
            bench.stage(args, 'ratchet', client, receipt)
            self.assertEqual((client / quality).read_text().split(), ['[Quality]', 'Effects=0', 'WorldFog=1'])
            self.assertEqual(receipt['runtime_sha256'][quality], bench.live.digest(client / quality))
            for family, effects, lights, gi in (('Lights', 1, True, False), ('AoBloom,Gi', 1, True, True),
                                                ('Shadows', 1, False, False), ('Gi', 0, False, False), ('1', 1, False, False)):
                args.effects, args.evidence_family = effects, family
                client = root / f'layer-evidence-{family}-{effects}'
                bench.stage(args, 'ratchet', client, {'runtime': {}})
                staged = (client / quality).read_text().split()
                self.assertEqual(('LocalLightLimit=64' in staged, 'GIRays=64' in staged), (lights, gi), family)
                self.assertEqual([s for s in staged if s.startswith('AttachedLightShadows=')],
                                 ['AttachedLightShadows=0'] if lights else [], family)
                if lights:
                    self.assertTrue({'PointShadowFacesPerFrame=6', 'AttachedShadowInner=40', 'ShadowRefreshCpuMs=3'} <= set(staged))
                    self.assertNotIn('ColdLampBounds', (client / quality).read_text())
                if gi:
                    self.assertTrue({'GIStrength=120', 'GIBounces=3', 'GIDistance=76', 'GIThreads=1'} <= set(staged))

    def test_layer_evidence_uses_packaged_quality_defaults(self):
        # test_quality_docs checks the packaged defaults against the shared C++ table.
        template = bench.live.fp.RENDERER / 'windows-package' / 'northlight-quality.ini'
        defaults = set(template.read_text(encoding='utf-8-sig').splitlines())
        for key, value in (bench.LAYER_LIGHTS_QUALITY | bench.LAYER_GI_QUALITY).items():
            with self.subTest(key=key):
                self.assertTrue(f';{key}={value}' in defaults, f'{key}={value} differs from the Quality preset')

    def test_layer_shadow_setup_sets_the_client_shadow_quality_to_zero(self):
        shadows = lambda family, effects=1, case='x64-vklayer': bench.layer_shadows_requested(
            Namespace(case=case, effects=effects, evidence_family=family))
        self.assertTrue(shadows('1') and shadows('Shadows') and shadows('AoBloom,Shadows'))
        self.assertTrue(shadows('Lights') and shadows('Gi') and shadows('AoBloom,Lights'))
        self.assertTrue(shadows('AoBloom') and shadows('Tideglass') and shadows('none'))   # Directional shadows need no evidence
        self.assertFalse(shadows('Lights', effects=0) or shadows('none', effects=0) or shadows('1', effects=None) or shadows('Shadows', case='x64-dxvk'))
        staged = bench.stage_native_shadow_quality(['SET gxApi "d3d11"', 'SET extShadowQuality "5"', 'SET x "1"'])
        self.assertEqual(staged, ['SET gxApi "d3d11"', 'SET x "1"', 'SET extShadowQuality "0"'])

    def test_vklayer_shadow_evidence_requires_native_ownership_and_the_sun_pass(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            args = Namespace(case='x64-vklayer', resolution='1280x720', vulkan_shaders=root / 'shaders', effects=1)
            (root / 'vulkan.log').write_text(
                'swapchain created 1280x720, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\nfirst frame presented\n')
            body = ('LAYER VK_LAYER_NORTHLIGHT loaded into WowClient64.exe (interface 2)\n'
                    f'MANIFEST {args.vulkan_shaders} records=2 spirvFilesHashed=2\n'
                    'EFFECTHOST frame over colour view 1 depth image 2 1280x720 ok=1\n'
                    'GATE evidence=Shadows\n'
                    'CONTACTAO first injection after world pass\nCONTACTBLOOM active\n'
                    'CONTACTAO settings: debug=0 bloom=1 worldfog=1 regionalfog=0 hide=none strength=0.600\n'
                    'OUTDOOR settings: fogclouds=1\nSKYCLOUDS settings: skyclouds=1\nTIDEGLASS settings: tideglassunderwater=0\n'
                    'SHOT wrote 1280x720 world target\n')
            log = root / 'northlight.vulkan.log'
            log.write_text(body, encoding='utf-8')
            self.assertTrue(bench.backend_evidence(args, root)['contact_ao'])   # no scene: no shadow expectation
            with self.assertRaisesRegex(ValueError, 'native owned=1'):
                bench.backend_evidence(args, root, 'ratchet')
            log.write_text(body + 'STATICSUN native owned=1 readable=1\n', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'STATICSUN active'):
                bench.backend_evidence(args, root, 'ratchet')
            body += 'STATICSUN native owned=1 readable=1\nWORLDCOMPOSITE active map=Eastern local=0 shadowed=0 gi=0\n'
            log.write_text(body, encoding='utf-8')
            bench.backend_evidence(args, root, 'ratchet')   # the composite replaces STATICSUN active
            body += 'STATICSUN active map=Eastern strength=125 afterPreAo=1\n'
            log.write_text(body, encoding='utf-8')
            bench.backend_evidence(args, root, 'ratchet')
            with self.assertRaisesRegex(ValueError, 'ACTORSHADOW'):
                bench.backend_evidence(args, root, 'crowd8')
            log.write_text(body + 'ACTORSHADOW selected=3 radius=40 level=0 candidates=3 small=0 mode=0\n', encoding='utf-8')
            bench.backend_evidence(args, root, 'crowd8')
            args.effects = 0   # Effects=0 turns every layer feature off, the shadow lines included
            with self.assertRaisesRegex(ValueError, 'staged Effects=0'):
                bench.backend_evidence(args, root, 'crowd8')

    def test_vklayer_checks_accepted_families_and_tideglass_passes(self):
        released = ('AO and bloom, Sky, haze, celestial and colour, Fog and atmosphere, Directional shadows, '
                    'Local lights, GI, Screen weather')
        shadows = 'STATICSUN native owned=1 readable=1\nSTATICSUN active map=Eastern strength=125 afterPreAo=1\n'
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            args = Namespace(case='x64-vklayer', resolution='1280x720', vulkan_shaders=root / 'shaders', effects=1)
            (root / 'vulkan.log').write_text(
                'swapchain created 1280x720, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\nfirst frame presented\n')

            def check(scene, family, passes, gate=None, accepted=released):
                args.evidence_family = family
                (root / 'northlight.vulkan.log').write_text(
                    'LAYER VK_LAYER_NORTHLIGHT loaded into WowClient64.exe (interface 2)\n'
                    f'MANIFEST {args.vulkan_shaders} records=2 spirvFilesHashed=2\n'
                    'EFFECTHOST frame over colour view 1 depth image 2 1280x720 ok=1\n'
                    f'GATE evidence={gate or family} accepted={accepted}\n'
                    'CONTACTAO first injection after world pass\nCONTACTBLOOM active\n'
                    'CONTACTAO settings: debug=0 bloom=1 worldfog=1 regionalfog=1 hide=none strength=0.600\n'
                    'OUTDOOR settings: fogclouds=1\nSKYCLOUDS settings: skyclouds=1\n'
                    f'TIDEGLASS settings: tideglassunderwater={int("Tideglass" in f"{gate or family} {accepted}")}\n'
                    'SHOT wrote 1280x720 world target\n' + passes, encoding='utf-8')
                return bench.backend_evidence(args, root, scene)
            for family in ('none', 'AoBloom'):
                with self.subTest(family=family):
                    self.assertTrue(check('ratchet', family, shadows)['contact_ao'])
                    with self.assertRaisesRegex(ValueError, 'native owned=1'):
                        check('ratchet', family, '')
            with self.assertRaisesRegex(ValueError, 'opened evidence families Tideglass'):
                check('crowd128', 'none', '', gate='Tideglass')
            surface = 'TIDEGLASS surface active material=water prefix=verified\n'
            underwater = 'TIDEGLASS underwater active medium=slime depth=4.12 source=client\n'
            magma = 'TIDEGLASS magma shade active source=Native patterns=authored shore=screen agitation=unavailable\n'
            slime = 'TIDEGLASS slime active map=Azeroth zone=1497 area=1497 source=client strength=1.00 highlights=0\n'
            for scene, witness in (('ratchet', surface), ('harbour', surface), ('underwater', underwater),
                                   ('sewers', underwater), ('magma', magma), ('undercity', slime)):
                for family, accepted in (('Tideglass', released), ('none', released + ', Tideglass')):
                    with self.subTest(scene=scene, family=family):
                        self.assertTrue(check(scene, family, shadows + witness, accepted=accepted)['layer_loaded'])
                        with self.assertRaisesRegex(ValueError, f'did not draw the liquid of {scene}'):
                            check(scene, family, shadows + 'TIDEGLASS static mirror active source=world-cache\n', accepted=accepted)
            check('crowd8', 'Tideglass', shadows + 'ACTORSHADOW selected=3 radius=40\n')
            draw = 'TIDEGLASS surface active material=water prefix=verified'
            self.assertEqual(check('harbour', 'Tideglass', f'10:00:00.000 [ 1] {draw}\n' * 2)['tideglass_draws'], [draw])
            self.assertEqual(check('harbour', 'AoBloom', 'TIDEGLASS liquid archive ready: water\n')['tideglass_draws'], [])
            for leak in (surface, magma, 'TIDEGLASS puddles active map=Kalimdor sky=palette\n',
                         'TIDEGLASS native rain impacts drawn count=15\n',
                         'TIDEGLASS actor reflection submitted flat-plane static-cache direct=2 height=1.0 faces=1\n',
                         'TIDEGLASS settings: tideglasssurface=1\n'):
                for family in ('AoBloom', 'none'):
                    with self.subTest(leak=leak, family=family), self.assertRaisesRegex(ValueError, 'with the family off'):
                        check('harbour', family, leak)

    def test_vklayer_regional_fog_follows_the_accepted_families(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            args = Namespace(case='x64-vklayer', resolution='1280x720', vulkan_shaders=root / 'shaders', effects=1)
            (root / 'vulkan.log').write_text(
                'swapchain created 1280x720, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\nfirst frame presented\n')
            log = root / 'northlight.vulkan.log'

            def write(gate, regional):
                log.write_text('LAYER VK_LAYER_NORTHLIGHT loaded into WowClient64.exe (interface 2)\n'
                               f'MANIFEST {args.vulkan_shaders} records=2 spirvFilesHashed=2\n'
                               'EFFECTHOST frame over colour view 1 depth image 2 1280x720 ok=1\n'
                               f'{gate}\n'
                               'CONTACTAO first injection after world pass\nCONTACTBLOOM active\n'
                               f'CONTACTAO settings: debug=0 bloom=1 worldfog=1 regionalfog={regional} hide=none strength=0.600\n'
                               'OUTDOOR settings: fogclouds=1\nSKYCLOUDS settings: skyclouds=1\n'
                               'TIDEGLASS settings: tideglassunderwater=0\nSHOT wrote 1280x720 world target\n', encoding='utf-8')

            # Fog is read from the accepted family names (they hold commas themselves), not only from the evidence tokens.
            accepted = 'AO and bloom, Sky, haze, celestial and colour, Fog and atmosphere, Local lights'
            write(f'GATE evidence=Shadows accepted={accepted}', 1)
            self.assertTrue(bench.backend_evidence(args, root)['contact_ao'])
            write(f'GATE evidence=Shadows accepted={accepted}', 0)
            with self.assertRaisesRegex(ValueError, 'staged Effects=1'):
                bench.backend_evidence(args, root)
            write('GATE evidence=Shadows accepted=AO and bloom, Sky, haze, celestial and colour', 0)
            self.assertTrue(bench.backend_evidence(args, root)['contact_ao'])
            write('GATE evidence=Fog accepted=none', 1)
            self.assertTrue(bench.backend_evidence(args, root)['contact_ao'])

    def test_vklayer_evidence_requires_the_player_layer_and_a_completed_world_snapshot(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            args = Namespace(case='x64-vklayer', resolution='1280x720', vulkan_shaders=root / 'shaders')
            (root / 'vulkan.log').write_text(
                'swapchain created 1280x720, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\nfirst frame presented\n')
            log = root / 'northlight.vulkan.log'
            header = ('LAYER VK_LAYER_NORTHLIGHT loaded into WowClient64.exe (interface 2)\n'
                      f'MANIFEST {args.vulkan_shaders} records=2 spirvFilesHashed=2\n'
                      'EFFECTHOST frame over colour view 1 depth image 2 1280x720 ok=1\n')
            log.write_text(header, encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'completed Vulkan world snapshot'):
                bench.backend_evidence(args, root)
            with log.open('a', encoding='utf-8') as stream:
                stream.write('CONTACTAO first injection after world pass\nSHOT wrote 1280x720 world target\n')
                stream.write('WSI surface formats count=7 appColorSpaceExt=0 scrgbAdvertised=1\n'
                             'WSI first present swapchain=2abcd frame=1 format=44 colorSpace=0 scrgb=0 result=0\n')
            info = bench.backend_evidence(args, root)
            self.assertEqual((info['contact_ao'], info['horizon_haze']), (True, False))
            self.assertEqual(info['layer_wsi_present'],
                             dict(swapchain='2abcd', frame=1, format=44, color_space=0, scrgb=False, result=0))
            self.assertEqual(info['layer_wsi_formats'], dict(count=7, app_color_space_extension=False, scrgb_advertised=True))
            args.require_hdr = True
            with self.assertRaisesRegex(ValueError, 'scRGB present'):
                bench.backend_evidence(args, root)
            with log.open('a', encoding='utf-8') as stream:
                stream.write('WSI surface formats count=9 appColorSpaceExt=1 scrgbAdvertised=1 hdr10Advertised=1\n'
                             'WSI first present swapchain=3abcd frame=2 format=97 colorSpace=1000104002 scrgb=1 result=0 hdr10=0\n')
            with self.assertRaisesRegex(ValueError, 'FP16 world'):
                bench.backend_evidence(args, root)
            with log.open('a', encoding='utf-8') as stream:
                stream.write('HDR stock world 1280x720 linearLighting=1 storage=fp16\n')
            info = bench.backend_evidence(args, root)
            self.assertTrue(info['hdr_scene_fp16'])
            self.assertEqual(info['layer_wsi_formats']['count'], 9)
            args.require_hdr = False
            args.water_snapshot = True
            with self.assertRaisesRegex(ValueError, 'pre-water color and depth snapshot'):
                bench.backend_evidence(args, root)
            with log.open('a', encoding='utf-8') as stream:
                stream.write('WATERSCENE captured prefix=secondary-boundary\nWATERSCENE captured prefix=mixed-secondary\n'
                             'AOACTOR indirect replay batches=7\nTIDEGLASS underwater active medium=water depth=4.125 source=archive\n')
                stream.write('HORIZONHAZE active\nWORLDFOG active\n'
                             'WORLDFOG terrain active map=Kalimdor ground=-26.8974 origin=(-1232 -4096) cells=4096\n'
                             'WORLDFOG noise active map=Kalimdor weight=0.25 seconds=1.5\n'
                             'WORLDFOG noise volume resident\nHORIZONHAZE edge active\nHORIZONHAZE solar active\n'
                             'RAINFOG active\nFOGCLOUDS active\nSKYCLOUDS active\nAOACTOR active method=3 draws=2\n')
            info = bench.backend_evidence(args, root)
            self.assertEqual(info['pre_water_snapshots'], ['mixed-secondary', 'secondary-boundary'])
            self.assertEqual(info['actor_indirect_batches'], 7)
            self.assertEqual(info['tideglass_underwater'], dict(medium='water', depth=4.125, source='archive'))
            args.water_snapshot = False
            args.require_water_surface = True
            with self.assertRaisesRegex(ValueError, 'Tideglass surface composite'):
                bench.backend_evidence(args, root)
            args.require_aurora = True
            with log.open('a', encoding='utf-8') as stream:
                stream.write('TIDEGLASS surface active material=water prefix=verified\n'
                             'TIDEGLASS native rain impacts drawn count=15\n'
                             'TIDEGLASS rain rings active model=native intensity=0.8\n')
            with self.assertRaisesRegex(ValueError, 'authenticate and render'):
                bench.backend_evidence(args, root)
            with log.open('a', encoding='utf-8') as stream:
                stream.write('AURORA active admitted=18 executed=18 ribbon=d6ed76479860b6a7 mask=5f9b4767929f6573\n')
            accepted = bench.backend_evidence(args, root)
            self.assertTrue(accepted['tideglass_surface'])
            self.assertTrue(accepted['tideglass_rain_rings'] and accepted['native_rain_splashes'])
            self.assertEqual((accepted['aurora']['admitted'], accepted['aurora']['executed']), (18, 18))
            args.require_water_surface = args.require_aurora = False
            self.assertTrue(info['horizon_haze'] and info['world_fog'])
            self.assertTrue(all(info[key] for key in ('haze_edge', 'haze_solar', 'rain_fog', 'fog_clouds', 'sky_clouds')))
            self.assertEqual(info['actor_ao'], dict(method=3, draws=2))
            self.assertEqual(info['fog_terrain'],
                             dict(map='Kalimdor', ground=-26.8974, origin=[-1232, -4096], cells=4096))
            self.assertEqual(info['fog_noise'], dict(map='Kalimdor', weight=.25, seconds=1.5, resident=True))
            with self.assertRaisesRegex(ValueError, 'loaded the Northlight Vulkan layer'):
                bench.backend_evidence(Namespace(case='stock-vulkan'), root)
            start = header.split('EFFECTHOST')[0]
            shot = 'SHOT wrote 1280x720 world target\n'
            off = '12:00:00.000 [  123] VULKAN world effects disabled\n'
            ao = 'CONTACTAO first injection after world pass\n'
            bloom = 'CONTACTBLOOM active\n'
            args.horizon_haze = 100
            body = header + ao + shot + 'CONTACTAO settings: strength=0.600 haze=100\n'
            log.write_text(body, encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'did not render the requested Horizon Haze'):
                bench.backend_evidence(args, root)
            log.write_text(body + 'HORIZONHAZE active\n', encoding='ascii')
            self.assertTrue(bench.backend_evidence(args, root)['horizon_haze'])
            args.horizon_haze = 0
            with self.assertRaisesRegex(ValueError, 'did not confirm staged Horizon Haze'):
                bench.backend_evidence(args, root)
            log.write_text(body.replace('haze=100', 'haze=0'), encoding='ascii')
            self.assertFalse(bench.backend_evidence(args, root)['horizon_haze'])
            args.horizon_haze = None
            for effects in (0, 1):
                args.effects = effects
                settings = (f'CONTACTAO settings: strength={.6 * effects:.3f} debug=0 masks=1 '
                            f'haze={50 * effects} bloom={effects} worldfog={effects} regionalfog={effects} '
                            f'nightbrightness={50 * effects} rainlens={effects} snowlens={effects} snowfrost={effects} sandlens={effects} hide=none\n'
                            f'OUTDOOR settings: fogclouds={effects}\n'
                            f'SKYCLOUDS settings: skyclouds={effects}\n'
                            f'TIDEGLASS settings: tideglassunderwater={effects}\n')
                evidence = (header + ao + bloom if effects else start + off) + shot
                log.write_text(evidence)
                with self.assertRaisesRegex(ValueError, 'staged Effects='):
                    bench.backend_evidence(args, root)
                log.write_text(settings + evidence)
                checked = bench.backend_evidence(args, root)
                self.assertEqual((checked['contact_ao'], checked['bloom']), (bool(effects), bool(effects)))
                self.assertFalse(checked['hdr_bloom'])
                if effects:
                    # An SDR pass may not be recorded when every frame uses HDR.
                    linear = (settings + header + ao + shot +
                              'WSI first present swapchain=3abcd frame=2 format=97 colorSpace=1000104002 scrgb=1 result=0\n'
                              'HDR stock world 1280x720 linearLighting=1 storage=fp16\n')
                    log.write_text(linear)
                    with self.assertRaisesRegex(ValueError, 'active Vulkan layer world pass'):
                        bench.backend_evidence(args, root)
                    log.write_text(linear + 'HDR world bloom active\n')
                    hdr = bench.backend_evidence(args, root)
                    self.assertTrue(hdr['hdr_bloom'] and hdr['bloom'])
                    log.write_text(linear.replace('scrgb=1', 'scrgb=0') + 'HDR world bloom active\n')
                    with self.assertRaisesRegex(ValueError, 'active Vulkan layer world pass'):
                        bench.backend_evidence(args, root)
                    log.write_text(settings + evidence)
                with log.open('a') as stream:
                    stream.write(off if effects else ao)
                with self.assertRaisesRegex(ValueError, f'Effects={effects}'):
                    bench.backend_evidence(args, root)
                if not effects:
                    for extra in ('RAINLENS active\n', 'WORLDFOG active\n', bloom, 'LOCALLIGHTS active map=Kalimdor count=3 batches=1 wide=0 flash=0 glint=0 size=640x360\n',
                                  'POINTSHADOW refresh map=Kalimdor slots=2 faces=12 limit=64\n',
                                  'WORLDCOMPOSITE active map=Kalimdor local=1 shadowed=0 gi=0\n',
                                  'LOCALPROBEGI active map=Kalimdor n=22 valid=27 complete=1 coarse=0 threads=1\n',
                                  'CATALOGUEFOG active map=Kalimdor medium=imported\n',
                                  'LOCALPROBEGI catalogue bounce map=Kalimdor points=2\n',
                                  'STATICSUN actors active map=Kalimdor direct draws=3\n',
                                  'STATICSUN actor indirect replay batches=58\n', 'WORLDFOG depth filter active\n',
                                  'TIDEGLASS actor reflection submitted flat-plane static-cache direct=0 indirect=79 height=0.000 faces=231596\n',
                                  'TIDEGLASS magma shade active source=Native patterns=authored shore=screen agitation=unavailable\n',
                                  'TIDEGLASS ship wakes active map=Kalimdor boats=1\n'):
                        log.write_text(settings + evidence + extra)
                        with self.assertRaisesRegex(ValueError, 'Effects=0'):
                            bench.backend_evidence(args, root)
                else:
                    log.write_text(settings + evidence + 'LOCALLIGHTS active map=Kalimdor count=3 batches=1 wide=0 flash=0 glint=0 size=640x360\n'
                                   'POINTSHADOW refresh map=Kalimdor slots=2 faces=12 limit=64\n'
                                   'WORLDCOMPOSITE active map=Kalimdor local=1 shadowed=0 gi=0\n'
                                   'LOCALPROBEGI active map=Kalimdor n=22 valid=27 complete=1 coarse=0 threads=1\n')
                    checked = bench.backend_evidence(args, root)
                    self.assertEqual((checked['local_lights'], checked['point_shadow_slots'], checked['world_composite'],
                                      checked['local_probe_gi']), (3, 2, True, 27))

    def test_vklayer_world_image_rejects_truncated_and_flat_captures(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            path = Path(temporary) / 'world.bmp'
            width, height = 64, 40
            header = bytearray(54)
            header[:2] = b'BM'
            struct.pack_into('<IIiiHHI', header, 10, 54, 40, width, -height, 1, 32, 0)
            path.write_bytes(header)
            with self.assertRaisesRegex(ValueError, 'Incomplete'):
                bench.vklayer_world_image(path, '64x40')
            path.write_bytes(header + bytes(width * height * 4))
            with self.assertRaisesRegex(ValueError, 'insufficient visible detail'):
                bench.vklayer_world_image(path, '64x40')
            row = bytes(4 * width // 2) + bytes([128] * (4 * width // 2))
            path.write_bytes(header + row * height)
            self.assertEqual(bench.vklayer_world_image(path, '64x40')['terrain_luma_p90'], 128)
            path.write_bytes(header + bytes((0, 179, 0, 255)) + row[4:] + row * (height - 1))
            self.assertEqual(bench.vklayer_world_image(path, '64x40', 1)['reflection_hit_pixels'], 1)
            path.write_bytes(header + bytes((179, 179, 0, 255)) + row[4:] + row * (height - 1))
            self.assertEqual(bench.vklayer_world_image(path, '64x40', 6)['static_mirror_hit_pixels'], 1)

    def test_crowd_shadow_contrast_flags_a_lit_or_blank_player_patch(self):
        from PIL import Image
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / 'shadow.png'
            shot = Image.new('RGB', (3840, 2160), (88, 41, 23))
            for value, expected in ((53, True), (101, False), (0, False)):
                shot.paste((value, 42, 30), (1828, 1800, 2008, 1904))
                shot.save(path, compress_level=1)
                self.assertEqual(bench.crowd_shadow_contrast(path)['visible'], expected)
            shot.crop((0, 0, 128, 128)).save(path)
            with self.assertRaises(ValueError):
                bench.crowd_shadow_contrast(path)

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

    def test_d3d11_color_chain_tracks_gpu_copies_and_frame_intervals_separately(self):
        ticks = {'start': 1_000_000_000, 'done': 2_000_000_000}
        prefix = '[ReShade] Northlight D3D11 color chain '
        lines = [prefix + f'gpuMs={ms:.6f} copies={copies} qpc={qpc} qpcHz=10'
                 for ms, copies, qpc in ((100, 8, 9), (3, 0, 10), (1, 2, 15), (2, 0, 20), (100, 8, 21))]
        lines.append(prefix + 'gpuMs=9.0 copies=5 qpc=0 qpcHz=0')
        profile = bench.d3d11_color_chain(lines, ticks, [10, 12, 14, 16])
        self.assertEqual(profile, {'samples': 3, 'gpu': {'p50_ms': 2, 'p95_ms': 3},
                                   'frame': {'p50_ms': 13, 'p95_ms': 16}, 'intermediate_copies': {0: 2, 2: 1}})
        with self.assertRaisesRegex(ValueError, 'color-chain GPU'):
            bench.d3d11_color_chain(lines[-2:], ticks, [10])

    def test_d3d11_color_chain_rejects_capture_and_unsupported_backends(self):
        for case, flags, reason in (
                ('x64-d3d11', ['--profile-d3d11-color-chain'], '--no-capture-frame'),
                ('x64-d3d11', ['--no-d3d11-direct-composite', '--effects', '0'], 'enabled effects'),
                ('stock-d3d11', ['--d3d11-direct-composite'], 'color-chain options'),
                ('x64-d3d11', ['--desktop', 'interactive', '--private-adapter-probe', 'probe.dll'], 'inactive desktop')):
            argv = ['benchmark_gameplay.py', '--case', case, '--output', 'unused', *flags]
            with (self.subTest(flags=flags), patch.object(sys, 'argv', argv),
                  patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                with self.assertRaises(SystemExit) as error:
                    bench.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn(reason, stderr.getvalue())

    def test_d3d11_private_probe_keeps_native_renderer_and_reports_grading(self):
        args = Namespace(case='x64-d3d11', msaa=4)
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            output = Path(temporary)
            (output / 'd3d11.log').write_text('device created: test\n')
            (output / 'WowClient64_d3d9.log').write_text('info: DXVK: v2.5\n')
            for grade in (0, 1):
                (output / 'ReShade.log').write_text(f'Northlight D3D11 world frame 60, MSAA x4, grade={grade}\n')
                backend = bench.backend_evidence(args, output)
                self.assertEqual(backend['regional_appearance'], bool(grade))
            report = {'runtime': {'case': args.case, 'window_class': 'GxWindowClassD3d11'},
                      'backend': backend, 'private_adapter_probe': 'probe.dll'}
            bench.write_runtime(output, report)
            self.assertEqual(report['runtime']['renderer'], 'D3D11')
            self.assertEqual(report['runtime']['dxvk'], 'adapter probe only')

    def test_d3d11_fog_profile_uses_qpc_window_and_excludes_missing_lamp_samples(self):
        ticks = {'start': 1_000_000_000, 'done': 2_000_000_000}
        prefix = '12:00:00 [123] Northlight D3D11 fog GPU '
        legacy = prefix + 'marchMs=0.500000 lampMs=-1.000000 mode=authored sources=2 qpc=10 qpcHz=10'
        tiled = prefix + 'marchMs=1.500000 lampMs=0.125000 mode=authored sources=2 tiled=1 qpc=20 qpcHz=10'
        outside = [legacy.replace('qpc=10', 'qpc=9'), tiled.replace('qpc=20', 'qpc=21'),
                   tiled.replace('qpcHz=10', 'qpcHz=0')]
        profile = bench.d3d11_fog_profile([legacy, *outside, tiled], ticks, require_tiles=True)
        self.assertEqual(profile['march'], {'samples': 2, 'p50_ms': 1.0, 'p95_ms': 1.5})
        self.assertEqual(profile['local_scattering'], {'samples': 1, 'p50_ms': .125, 'p95_ms': .125})
        self.assertEqual([row['tiled_sources'] for row in profile['samples']], [0, 1])
        self.assertEqual(bench.d3d11_fog_profile([legacy], ticks)['local_scattering'], {'samples': 0})
        with self.assertRaisesRegex(ValueError, 'tiled actor fog'):
            bench.d3d11_fog_profile([legacy, *outside], ticks, require_tiles=True)
        with self.assertRaisesRegex(ValueError, 'GPU timestamps'):
            bench.d3d11_fog_profile(outside, ticks)

    def test_d3d11_fog_options_require_an_active_addon_and_separate_timing_from_capture(self):
        for case, option, extra in (
                ('x64-d3d11', '--profile-d3d11-fog', []),
                ('x64-d3d11', '--profile-d3d11-fog', ['--no-capture-frame', '--effects', '0']),
                ('x64-d3d11', '--d3d11-fog-tiles', ['--effects', '0']),
                ('x64-vklayer', '--profile-d3d11-fog', ['--no-capture-frame']),
                ('stock-d3d11', '--d3d11-fog-tiles', [])):
            argv = ['benchmark_gameplay.py', '--case', case, '--output', 'unused', option, *extra]
            with (self.subTest(argv=argv), patch.object(sys, 'argv', argv),
                  patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                with self.assertRaises(SystemExit) as error:
                    bench.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn(f'{option} requires', stderr.getvalue())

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

    def test_vklayer_pass_gpu_reads_periodic_layer_lines_inside_the_timing_window(self):
        start = datetime(2026, 12, 20, 10, 0, 0, 0)
        done = start + timedelta(seconds=10)
        lines = [
            '09:59:59.900 [ 1] EFFECTS gpu ms per pass (periodic, 30 world passes): scene copy 9.000',
            '10:00:02.000 [ 1] EFFECTS gpu ms per pass (periodic, 30 world passes): scene copy 1.000, ao 2.000',
            '10:00:04.000 [ 1] EFFECTS gpu ms per pass (periodic, 10 world passes): scene copy 3.000, ao 4.000',
            '10:00:11.000 [ 1] EFFECTS gpu ms per pass (periodic, 30 world passes): ao 9.000',
            '10:00:05.000 [ 1] EFFECTS gpu ms per pass (device destroyed, 5 world passes): ao 9.000',
        ]
        result = bench.vklayer_pass_gpu(lines, start.timestamp() * 1e9, done.timestamp() * 1e9)
        self.assertEqual((result['samples'], result['world_passes']), (2, 40))
        self.assertAlmostEqual(result['passes']['scene copy'], 1.5)
        self.assertAlmostEqual(result['passes']['ao'], 2.5)
        with self.assertRaisesRegex(ValueError, 'EFFECTS gpu ms'):
            bench.vklayer_pass_gpu(lines[:1], start.timestamp() * 1e9, done.timestamp() * 1e9)

    def test_validation_is_limited_to_the_vulkan_layer_case(self):
        for case, accepted in (('stock-vulkan', False), ('native-vulkan', False), ('x64-vklayer', True)):
            argv = ['benchmark_gameplay.py', '--case', case, '--output', 'unused', '--validation']
            with (self.subTest(case=case), patch.object(sys, 'argv', argv),
                  patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                try:
                    bench.main()
                except BaseException:
                    pass
            self.assertEqual('--validation requires the x64-vklayer case' not in stderr.getvalue(), accepted)

    def test_render_profile_is_accepted_for_the_vulkan_layer_case(self):
        argv = ['benchmark_gameplay.py', '--case', 'x64-vklayer', '--output', 'unused', '--render-profile']
        with patch.object(sys, 'argv', argv), patch.object(sys, 'stderr', new_callable=StringIO) as stderr:
            try:
                bench.main()
            except BaseException:
                pass
        self.assertNotIn('--render-profile requires a Northlight', stderr.getvalue())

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

    def test_native_classic_presentation_reports_hdr10(self):
        observed = {'window_class': 'GxWindowClassD3d', 'd3d9on12_loaded': False}
        lines = ['HDR experimental requested=1 active=1 stream=0 mode=HDR10']
        result = runtime.evidence(observed, lines, [], [], [], [])
        self.assertEqual((result['presentation'], result['d3d9on12']), ('HDR10', 'off'))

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


class TideglassComparisonTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory(dir=bench.live.fp.output_dir())
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def write(self, files):
        for name, data in files.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data if isinstance(data, bytes) else data.encode())

    def inputs(self, native_reader=b'ReflectionOwnedTextureCacheMiB'):
        self.write({'client/WowClient64.exe': b'stock', 'client/water.ini': '[Water]\nClarity=9\n',
                    'client/world-cache/Kalimdor/36_31.fg3': b'FGS3' + bytes(8),
                    'client/northlight-quality.ini': '[Quality]\nPreset=Performance\n',
                    'client/appearance-presets/Client.ini': 'client',
                    'runtime/WowClientNorthlight64.exe': b'\0ReflectionDistance\0ShortReflectionDistance\0' + native_reader,
                    **{f'runtime/{name}': b'dll' for name in ('d3d9.dll', 'northlight-assets.bin', 'water-core.dll', 'backend.dll')},
                    'runtime/water.ini': '[Water]\nClarity=1\n', 'runtime/shadow-range-profiles.ini': 'runtime',
                    **{f'runtime/{path.as_posix()}': b'layer' for path in bench.VKLAYER_FILES},
                    'shared/water.ini': '; both\r\n[Water]\r\nClarity=2\r\nReflectionDistance=2\r\nshortreflectiondistance = 1\r\n'
                                        '[RegionalSlime]\r\n1497=0.5\r\n',
                    'shared/northlight-quality.ini': '[Quality]\nPreset=Balanced\nRenderProfile=1\nEffects=1\n',
                    'shared/appearance-presets/Shared.ini': 'shared'})

    def stage(self, case, name, **options):
        client, runtime = self.root / 'client', self.root / 'runtime'
        args = Namespace(**{'case': case, 'client': client, 'data': client / 'Data', 'runtime': runtime, 'render_profile': False,
                            'backend': runtime / 'backend.dll', 'effects': None if case == 'native-vulkan' else 1,
                            'evidence_family': 'Tideglass', 'shared_settings': self.root / 'shared', **options})
        report = {'runtime': {}}
        copies = [Path('WowClient64.exe'), Path('world-cache/Kalimdor/36_31.fg3'), Path('northlight-quality.ini')]
        with (patch.object(bench.live, 'copies', return_value=copies), patch.object(bench.live, 'stage_pe'),
              patch.object(bench.live, 'link_asset', side_effect=bench.shutil.copyfile),
              patch.object(bench.client_archives, 'chain', return_value=[])):
            bench.stage(args, 'harbour', self.root / name, report)
        return report

    def test_every_backend_gets_the_same_shared_settings_and_the_originals_stay(self):
        self.inputs()
        digests = lambda: {path: bench.live.digest(path) for name in ('client', 'runtime', 'shared')
                           for path in (self.root / name).rglob('*') if path.is_file()}
        before = digests()
        settings = {}
        for case in tideglass_receipt.CASES:
            with self.subTest(case=case):
                report = self.stage(case, case)
                settings[case] = report['settings']
                staged = self.root / case
                self.assertEqual((staged / 'water.ini').read_bytes(), (self.root / 'shared/water.ini').read_bytes())
                self.assertEqual([path.name for path in (staged / 'appearance-presets').iterdir()], ['Shared.ini'])
                self.assertFalse((staged / 'shadow-range-profiles.ini').exists())
                self.assertEqual(settings[case]['quality']['RenderProfile'], '0')
                self.assertEqual(settings[case]['quality']['Preset'], 'Balanced')
                self.assertEqual(settings[case]['water']['Clarity'], '2')
                self.assertEqual(settings[case]['regional_slime'], {'1497': '0.5'})
                self.assertEqual(settings[case]['reflection_distance']['resolved'], 'far')
                self.assertEqual(settings[case]['files']['water.ini'], bench.live.digest(staged / 'water.ini'))
        self.assertEqual(settings['x64-dxvk']['shared_files'], settings['x64-vklayer']['shared_files'])
        self.assertEqual(settings['x64-dxvk']['shared_files'], settings['native-vulkan']['shared_files'])
        self.assertEqual(settings['x64-vklayer']['overrides']['quality'], {'RenderProfile': '0', 'Effects': '1'})
        self.assertEqual(digests(), before)
        self.assertEqual(self.stage('x64-vklayer', 'own', shared_settings=None)['settings']['water']['Clarity'], '1')
        (self.root / 'shared/water.ini').unlink()
        with self.assertRaisesRegex(ValueError, 'needs water.ini'):
            self.stage('x64-vklayer', 'incomplete')

    def test_reflection_distance_is_staged_in_the_form_the_native_client_reads(self):
        self.inputs()
        for choice, expected, resolved in (('short', {'ReflectionDistance': '1'}, 'short'),
                                           ('standard', {'ReflectionDistance': '0'}, 'standard'),
                                           ('legacy-short', {'ShortReflectionDistance': '1'}, 'short'),
                                           ('legacy-standard', {'ShortReflectionDistance': '0'}, 'standard')):
            for case in tideglass_receipt.CASES:
                with self.subTest(choice=choice, case=case):
                    report = self.stage(case, f'{case}-{choice}', reflection_distance=choice)
                    water = report['settings']['water']
                    self.assertEqual({key: value for key, value in water.items() if 'reflectiondistance' in key.lower()}, expected)
                    self.assertEqual(water['Clarity'], '2')
                    self.assertEqual(report['settings']['overrides']['water'], expected)
                    self.assertEqual(report['settings']['reflection_distance']['resolved'], resolved)
        self.inputs(native_reader=b'')
        old = self.stage('native-vulkan', 'old', reflection_distance='legacy-short')['settings']['reflection_distance']
        self.assertEqual((old['reader'], old['resolved']), ('legacy', 'short'))
        with self.assertRaisesRegex(ValueError, 'cannot read ReflectionDistance'):
            self.stage('native-vulkan', 'old-canonical', reflection_distance='short')
        (self.root / 'runtime/WowClientNorthlight64.exe').write_bytes(b'no water settings')
        with self.assertRaisesRegex(ValueError, 'unknown settings reader'):
            self.stage('native-vulkan', 'unknown', reflection_distance='legacy-short')
        resolve = tideglass_receipt.resolve_reflection_distance
        self.assertEqual(resolve({'ReflectionDistance': '2', 'ShortReflectionDistance': '1'}, 'legacy'), ('ShortReflectionDistance', 'short'))
        self.assertEqual(resolve({'ReflectionDistance': '7'}, 'canonical'), ('ReflectionDistance', None))
        self.assertEqual(resolve({}, 'canonical'), ('default', 'standard'))
        self.assertEqual(resolve({'ReflectionDistance': '1'}, 'unknown'), (None, None))

    def attempt(self, case, name, *, status_error=None, yards=528, draws=('TIDEGLASS surface active',), **options):
        args = Namespace(**{
            'case': case, 'output': self.root / name, 'resolution': '1280x720', 'msaa': 1, 'locale': 'enUS', 'desktop': 'private',
            'render_profile': False, 'effects': None if case == 'native-vulkan' else 1, 'evidence_family': 'Tideglass',
            'keep_client': False, 'rain': True, 'shared_settings': self.root / 'shared', 'client': self.root / 'client',
            'data': self.root / 'client/Data', 'runtime': self.root / 'runtime', 'backend': self.root / 'runtime/backend.dll', **options})
        renderer = 'dxvk' if case == 'x64-dxvk' else 'Vulkan'

        def measure(args, scene, output, client, report):
            bench.verify_launched_client(client / bench.CASES[case][0], report)
            report['graphics_preset_sha256'] = 'a' * 64
            if case != 'x64-dxvk':
                report['runtime_sha256']['Vulkan manifest.txt'] = 'b' * 64
            if status_error:
                raise status_error
            (output / 'game-screenshot.png').write_bytes(name.encode())
            report['timing'] = {'avg_fps': 90.0}
            report['frame_images'] = {'game_screenshot': dict(
                file='game-screenshot.png', stage='SDR', width=1280, height=720, sha256=bench.live.digest(output / 'game-screenshot.png'))}
            if case == 'x64-dxvk':
                (output / 'WowClient64_d3d9.log').write_text('info:  Found device: RTX 3080 (NVIDIA 621.1.0)\n')
                (output / 'water-core.log').write_text(f'owned receiving body=0 continuations=2 complete_reach={yards}.0\n')
            elif case == 'x64-vklayer' and draws and yards:
                (output / 'northlight.vulkan.log').write_text(
                    f'TIDEGLASS static mirror ready map=Kalimdor nodes=9 bytes=8 radius=700 reach=320 of {yards} details=0\n')

        backend = {'tideglass_draws': list(draws), 'tideglass_witness': 'TIDEGLASS x64 water surface shaded 1',
                   'adapter': {'device': 'RTX 3080'} if renderer == 'dxvk' else
                   "vulkan: chose adapter 0 'RTX 3080' out of 1: discrete, api 1.4.357, driver 621.1.0.0, VID 10de"}
        copies = [Path('WowClient64.exe'), Path('world-cache/Kalimdor/36_31.fg3')]
        with (patch.object(bench.live, 'copies', return_value=copies), patch.object(bench.live, 'stage_pe'),
              patch.object(bench.live, 'link_asset', side_effect=bench.shutil.copyfile),
              patch.object(bench.client_archives, 'chain', return_value=[]),
              patch.object(bench, 'measure', side_effect=measure), patch.object(bench, 'backend_evidence', return_value=backend),
              patch.object(bench, 'vklayer_world_image', return_value={}), patch.object(sys, 'stdout', new_callable=StringIO)):
            bench.attempt(args, 'harbour')
        path = args.output / case / 'harbour/result.json'
        return path, json.loads(path.read_text())

    def test_explore_attempt_reports_no_measurement(self):
        self.inputs()
        _, report = self.attempt('x64-vklayer', 'explore', explore=True)
        self.assertEqual(report['status'], 'EXPLORED')
        self.assertNotIn('backend', report)
        self.assertNotIn('receipt', report)
        self.assertFalse(any('NorthlightGameplayBenchmark' in name for name in report['runtime_sha256']))
        _, report = self.attempt('x64-vklayer', 'explore-failed', explore=True, status_error=ValueError('client exited'))
        self.assertEqual((report['status'], report['error']), ('FAIL', 'client exited'))

    def test_receipts_identify_passed_and_failed_attempts(self):
        self.inputs()
        runs = set()
        for case in tideglass_receipt.CASES:
            with self.subTest(case=case):
                path, report = self.attempt(case, f'run-{case}')
                receipt = report['receipt']
                self.assertEqual((report['status'], receipt['missing']), ('PASS', []))
                runs.add(receipt['run']['id'])
                client = 'runtime/WowClientNorthlight64.exe' if case == 'native-vulkan' else 'client/WowClient64.exe'
                self.assertEqual(receipt['client_sha256'], bench.live.digest(self.root / client))
                self.assertEqual(receipt['renderer_sha256'], report['runtime_sha256'][tideglass_receipt.RENDERERS[case]])
                self.assertEqual((receipt['gpu'], receipt['weather'], receipt['preset']), ('RTX 3080', 'rain', 'Balanced'))
                self.assertTrue(receipt['driver'].startswith('621.1.0'))
                self.assertEqual(receipt['timings']['timing']['avg_fps'], 90.0)
                self.assertEqual(receipt['images']['game_screenshot']['sha256'], bench.live.digest(path.with_name('game-screenshot.png')))
                self.assertFalse((path.parent / 'client').exists())
        path, report = self.attempt('x64-vklayer', 'failed', status_error=ValueError('client exited'))
        self.assertEqual((report['status'], report['error']), ('FAIL', 'client exited'))
        self.assertEqual(report['receipt']['status'], 'FAIL')
        self.assertTrue({'gpu', 'driver', 'timings', 'images'} <= set(report['receipt']['missing']))
        self.assertEqual(report['receipt']['settings']['water']['Clarity'], '2')
        runs.add(report['receipt']['run']['id'])
        self.assertEqual(len(runs), 4)
        with self.assertRaisesRegex(ValueError, 'not a passed run'):
            tideglass_receipt.load(path)
        with self.assertRaises(FileExistsError):
            self.attempt('x64-vklayer', 'failed')
        self.assertEqual(json.loads(path.read_text()), report)
        with self.assertRaises(KeyboardInterrupt):
            self.attempt('x64-vklayer', 'interrupted', status_error=KeyboardInterrupt())
        self.assertTrue((self.root / 'interrupted/x64-vklayer/harbour').is_dir())
        self.assertFalse((self.root / 'interrupted/x64-vklayer/harbour/result.json').exists())

    def test_requested_distance_needs_the_renderer_log(self):
        self.inputs()
        for case in ('x64-vklayer', 'x64-dxvk'):
            for yards, status in ((480, 'PASS'), (528, 'FAIL'), (224, 'FAIL')):
                with self.subTest(case=case, yards=yards):
                    _, report = self.attempt(case, f'{case}-{yards}', yards=yards, reflection_distance='short')
                    self.assertEqual((report['status'], report['receipt']['status']), (status, status))
                    self.assertEqual(report['receipt']['settings']['reflection_distance']['logged_yards'], [yards])
                    if status == 'FAIL':
                        self.assertIn('Reflection distance short not confirmed', report['error'])

    def test_receipt_pairs_must_match(self):
        self.inputs()
        pair = lambda first, second: tideglass_receipt.verify_pair(*(tideglass_receipt.load(run[0]) for run in (first, second)))
        for form in ('', 'legacy-'):
            layer = {name: self.attempt('x64-vklayer', f'layer-{form}{name}', yards=yards, reflection_distance=form + name)
                     for name, yards in (('short', 480), ('standard', 528))}
            native = {name: self.attempt('native-vulkan', f'native-{form}{name}', reflection_distance=form + name) for name in layer}
            for name in layer:
                result = pair(native[name], layer[name])
                self.assertEqual((result['comparison'], result['reflection_distance']), ('backends', name))
            with self.assertRaisesRegex(ValueError, 'distances differ'):
                pair(native['short'], layer['standard'])
        on = self.attempt('x64-vklayer', 'on', reflection_distance='standard')
        d3d9 = self.attempt('x64-dxvk', 'd3d9', reflection_distance='standard')
        self.assertEqual(pair(d3d9, on)['comparison'], 'backends')
        control = self.attempt('x64-vklayer', 'control', reflection_distance='standard', evidence_family='AoBloom', draws=())
        self.assertEqual(pair(on, control)['comparison'], 'family-control')
        effects_off = self.attempt('x64-vklayer', 'off', reflection_distance='standard', effects=0, draws=())
        self.assertEqual(pair(on, effects_off)['comparison'], 'effects-off')
        for off in (control, effects_off):
            with self.assertRaisesRegex(ValueError, 'x64-vklayer ran with Tideglass off'):
                pair(d3d9, off)
        for second, error in ((on, 'same run'), (self.attempt('x64-vklayer', 'again', reflection_distance='standard'), 'another evidence family'),
                              (self.attempt('x64-vklayer', 'leak', reflection_distance='standard', evidence_family='AoBloom'), 'zero Tideglass draws'),
                              (self.attempt('x64-vklayer', 'dry', reflection_distance='standard', evidence_family='AoBloom', draws=(), rain=False),
                               'do not match .weather.')):
            with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                pair(on, second)
        self.write({'shared/water.ini': '[Water]\nClarity=3\n'})
        with self.assertRaisesRegex(ValueError, 'shared settings files, water.clarity'):
            pair(self.attempt('x64-dxvk', 'other-water', reflection_distance='standard'), on)
        on[0].with_name('game-screenshot.png').write_bytes(b'replaced')
        with self.assertRaisesRegex(ValueError, 'differs from its receipt'):
            tideglass_receipt.load(on[0])

    def test_lava_needs_no_logged_reflection_distance(self):
        self.inputs()
        pair = lambda run: tideglass_receipt.verify_pair(*(tideglass_receipt.load(path) for path in (d3d9, run[0])))
        d3d9, _ = self.attempt('x64-dxvk', 'd3d9', yards=816)
        lava = ('TIDEGLASS liquid medium active map=Azeroth slime=0 magma=1',
                'TIDEGLASS magma receiver active material=magma draws=6 prefix=verified',
                'TIDEGLASS magma halo prepared 480x270 source=typed-receiver',
                'TIDEGLASS ground heights active map=Azeroth terrain=1 liquid=1 slime=0')
        self.assertEqual(pair(self.attempt('x64-vklayer', 'lava', yards=None, draws=lava))['reflection_distance'], 'far')
        for name, yards, draws in (('water', None, (*lava, 'TIDEGLASS surface active material=water prefix=verified')),
                                   ('puddles', None, (*lava, 'TIDEGLASS puddles active map=Azeroth sky=fog')),
                                   ('slime', None, ('TIDEGLASS liquid medium active map=Azeroth slime=1 magma=1', *lava[1:])),
                                   ('no-lava', None, lava[-1:]),
                                   ('wrong-distance', 480, lava)):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'far not confirmed'):
                pair(self.attempt('x64-vklayer', name, yards=yards, draws=draws))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows benchmark main() required')
    def test_comparison_options_reject_other_backends_and_used_outputs(self):
        self.inputs()
        self.write({'shaders/manifest.txt': 'manifest', 'used/kept.txt': 'first run'})
        def run(case, *options, output='new'):
            argv = ['benchmark_gameplay.py', '--case', case, '--scene', 'harbour', '--client', str(self.root / 'client'),
                    '--data', str(self.root / 'data'), '--runtime', str(self.root / 'runtime'), '--resolution', '1280x720',
                    '--backend', str(self.root / 'runtime/backend.dll'), '--vulkan-shaders', str(self.root / 'shaders'),
                    '--output', str(self.root / output), *options]
            with (patch.object(sys, 'argv', argv), patch.object(sys, 'stderr', new_callable=StringIO) as stderr,
                  patch.object(bench.live.fp, 'is_client', return_value=True), patch.object(bench.live, 'data_locale', return_value='enUS'),
                  patch.object(bench, 'primary_display_pixels', return_value=(1920, 1080)),
                  patch.object(bench, 'run_scenes', return_value=[{'status': 'PASS'}]) as scenes):
                try:
                    return bench.main(), scenes.call_args.args[0]
                except SystemExit:
                    return stderr.getvalue()
        shared = ('--shared-settings', str(self.root / 'shared'))
        code, args = run('x64-dxvk', *shared, '--reflection-distance', 'short')
        self.assertEqual((code, args.capture_frame, args.shared_settings), (0, True, (self.root / 'shared').resolve()))
        self.assertIn('require one of', run('x64-native', *shared))
        self.assertIn('require one of', run('stock-vulkan', '--reflection-distance', 'short'))
        self.assertIn('needs captured images', run('x64-dxvk', *shared, '--no-capture-frame'))
        self.assertIn('needs northlight-quality.ini and water.ini', run('x64-dxvk', '--shared-settings', str(self.root / 'client/world-cache')))
        self.assertIn('disjoint', run('x64-dxvk', *shared, output='shared/run'))
        with self.assertRaises(FileExistsError):
            run('x64-dxvk', *shared, output='used')
        self.assertEqual((self.root / 'used/kept.txt').read_text(), 'first run')


class StressRouteTests(unittest.TestCase):
    def test_stress_quality_keeps_procedural_clouds_opt_in(self):
        stress = bench.stress_route
        stop = stress.STOPS[0]
        x, y = stress.tile(fixture.spawn_for(stop.scene))
        map_name = fixture.map_for(stop.scene)[2]
        with (TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary,
              patch.object(bench.live, 'stage_pe'), patch.object(bench.live, 'link_asset'),
              patch.object(stress, 'STOPS', (stop,))):
            root = Path(temporary)
            data = root / 'Data'
            (data / 'enGB').mkdir(parents=True)
            (data / 'enGB/locale-enGB.MPQ').touch()
            cache = root / 'world-cache' / map_name
            cache.mkdir(parents=True)
            (cache / f'{x}_{y}.fg3').write_bytes(b'FGS3' + bytes(8))
            for name in ('Wow.exe', 'd3d9.dll', 'northlight-assets.bin'):
                (root / name).touch()
            args = Namespace(case='x86-native', client=root, data=data, runtime=root, render_profile=False)
            template = root / 'northlight-quality.ini'
            for index, value in enumerate((';SkyClouds=0', 'SkyClouds=1')):
                template.write_text(f'[Quality]\n{value}\n', encoding='ascii')
                client = root / f'staged-{index}'
                bench.stage(args, stress.SCENE, client, {'runtime': {}})
                staged = (client / template.name).read_text(encoding='ascii').splitlines()
                self.assertEqual([line for line in staged if 'SkyClouds=' in line], [value])
                self.assertIn('FogClouds=1', staged)

    def assets(self):
        return {'spell_kits': [32], 'actors': [
            {'model': f'body{i}.m2', 'display': i+1, 'baked_outfit': 0, 'scale': 1.,
             'item': 2000+i, 'item_display': 3000+i, 'weapon': f'weapon{i}.m2'}
            for i in range(bench.stress_route.COUNT)]}

    def test_crowd_visibility_keeps_depth_rejection_separate(self):
        timing = dict(first_present=100, last_present=130)
        line = ('CROWD_VISIBILITY frame=100 kind=0 draws=8 zero=5 tiny=1 triangles=30 rejectedTriangles=20 '
                'unknown=1 paired=7 depth=3 depthTriangles=10 other=2 reverse=0 bounded=2 boundedDepth=1 stride=8')
        ready = 'CROWD_QUERY_READY frame=120 drawsLater=256 checks=8 ready=4 zero=3'
        result = bench.crowd_visibility([line, ready, line.replace('kind=0', 'kind=2'),
                                         line.replace('frame=100', 'frame=99')], timing)
        self.assertEqual(result['query_readiness_by_draw_delay']['256']['ready'], 4)
        self.assertEqual(result['total']['zero'], 10)
        self.assertEqual(result['total']['boundedDepth'], 2)
        self.assertEqual(result['by_kind']['opaque']['other'], 2)
        self.assertEqual(result['sampled_frames'], 1)
        self.assertEqual(result['depth_rejected_fraction'], 3 / 7)
        for lines in ([], [line, line], [line, ready.replace('ready=4', 'ready=9')], [line.replace('depth=3', 'depth=4')],
                      [line.replace('reverse=0', 'reverse=1')], [line.replace('paired=7', 'paired=1')]):
            with self.assertRaises(ValueError):
                bench.crowd_visibility(lines, timing)

    def test_crowd_video_detects_large_single_frame_changes(self):
        dark = bytes(100)
        bright = bytes([255]) * 100
        small = bytes([40]) * 4 + bytes(96)
        self.assertEqual(bench.crowd_video_transients([dark, small, dark], 101), 4)
        self.assertEqual(bench.crowd_video_transients([dark, bright, bright, dark], 101), 0)
        with self.assertRaisesRegex(ValueError, r'frames \[102, 105\]'):
            bench.crowd_video_transients([dark, bright, dark, dark, bright, dark], 101)

    @patch.object(bench, 'crowd_frame_luma', return_value=[bytes(100)] * 3)
    @patch.object(Path, 'open')
    def test_crowd_video_requires_full_consecutive_sequence(self, opened, luma):
        line = 'CROWD_VIDEO first=123 last=432 count=310 width=1920 height=1080'
        with patch.object(Path, 'is_file', return_value=True), patch.object(Path, 'stat') as stat:
            stat.return_value.st_size = 310 * 1920 * 1080 * 4
            result = bench.crowd_video_report([line], Path('video'))
            self.assertEqual(result['first_frame'], 123)
            self.assertFalse(result['fps_eligible'])
            for rows in ([], [line, line], [line.replace('432', '431')], ['CROWD_VIDEO failed frame=431']):
                with self.assertRaises(ValueError):
                    bench.crowd_video_report(rows, Path('video'))
            stat.return_value.st_size -= 4
            with self.assertRaises(ValueError):
                bench.crowd_video_report([line], Path('video'))

    def test_entry_trial_distinguishes_proposals_skips_and_audits(self):
        timing = dict(first_present=101, last_present=131)
        line = ('CROWD_ENTRY frame=107 eligible=80 queries=1 issued=6 ready=5 hidden=4 '
                'bounded=4 candidates=3 skipped=0 retained=0 errors=0')
        cull = line.replace('skipped=0 retained=0', 'skipped=3 retained=1')
        audit = 'CROWD_AUDIT frame=107 expected=3 verified=3 visible=0 unknown=0 errors=0'
        self.assertEqual(bench.crowd_entry_report([line, audit], timing, 'verify')['total']['verified'], 3)
        self.assertEqual(bench.crowd_entry_report([cull], timing, 'cull')['skipped_fraction'], 3 / 80)
        for rows in ([line], [line, audit, audit], [line, audit.replace('visible=0', 'visible=1')],
                     [line, audit.replace('verified=3', 'verified=2')], [line, audit.replace('unknown=0', 'unknown=1')],
                     [line, audit.replace('frame=107', 'frame=102')], [cull, audit],
                     [line, audit.replace('expected=3 verified=3', 'expected=2 verified=2')],
                     [line, audit, line.replace('frame=107', 'frame=120')]):
            with self.assertRaises(ValueError):
                bench.crowd_entry_report(rows, timing, 'verify')
        for rows in ([], [line], [cull, cull], [cull.replace('retained=1', 'retained=4')],
                     [cull.replace('hidden=4', 'hidden=2')], [cull.replace('errors=0', 'errors=1')]):
            with self.assertRaises(ValueError):
                bench.crowd_entry_report(rows, timing, 'cull')

    def test_replay_duration_is_checked_against_the_requested_window(self):
        normal = events('crowd512')
        long_run = [row.replace('tick_ns=11000000000', 'tick_ns=61000000000')
                    .replace(':10000.000', ':60000.000').replace('10.000', '60.000') for row in normal]
        self.assertEqual(bench.read_timing(long_run, 'crowd512', 60)[0]['timing']['window_seconds'], 60)
        with self.assertRaises(ValueError):
            bench.read_timing(long_run, 'crowd512')
        with self.assertRaises(ValueError):
            bench.read_timing(normal, 'crowd512', 60)

    def test_m2_producer_requires_verified_packets_and_complete_cycles(self):
        timing = {'first_present': 0, 'last_present': 127}

        def row(i, verify=False):
            active = int(verify or 16 <= i % 64 < 48)
            audit = int(verify or i % 16 == 2)
            return (f'M2_PRODUCER frame={i} active={active} audit={audit} elapsed=3000000 waits=1000000 '
                    f'replay=4000000 eligible={active*7} grouped={active*6} lighting={active*3} material={active*3} '
                    f'shaders={active*6} submitted={active*6} joined={active*5} uploads={active*4} '
                    f'draws={active*7} checked={active*audit*7} failed=0')

        intervals = [(i, 42 if 16 <= i % 64 < 48 else 50) for i in range(128)]
        lines = [row(i) for i in range(128)]
        cycles = bench.model_producer_comparison(lines, timing, intervals, 'rotate')['cycles']
        self.assertEqual(len(cycles), 2)
        self.assertEqual(cycles[1]['control']['present_ms'], 50)
        self.assertEqual(cycles[0]['producer']['producer_ms'], 2)
        self.assertEqual(cycles[0]['producer']['present_ms'], 42)
        verify = [row(i, True) for i in range(128)]
        self.assertEqual(bench.model_producer_comparison(verify, timing, intervals, 'verify')['totals']['checked'], 896)
        for old, new in (('checked=7', 'checked=6'), ('failed=0', 'failed=1'), ('submitted=6', 'submitted=4'),
                         ('joined=5', 'joined=0'), ('uploads=4', 'uploads=0'), ('draws=7', 'draws=6')):
            with self.assertRaises(ValueError):
                bench.model_producer_comparison([s.replace(old, new) for s in verify], timing, intervals, 'verify')
        for bad in (lines[1:], lines + lines[:1], verify):
            with self.assertRaises(ValueError):
                bench.model_producer_comparison(bad, timing, intervals, 'rotate')

    def test_replay_work_checks_both_arms_and_upload_ranges(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        a = 'REPLAY_WORK frame=40 active=0 probes=0 hits=0 uploads=0 bytes=0'
        b = 'REPLAY_WORK frame=56 active=1 probes=500 hits=381 uploads=2 bytes=128'
        result = bench.replay_comparison([a, b], timing, intervals, 'rotate')
        self.assertEqual((result['control_ms'], result['fast_ms'], result['fast_wins']), (50., 46., 1))
        self.assertEqual(bench.replay_comparison([b], timing, intervals, 'on')['samples'][0]['hits'], 381)
        for lines in ([a], [b], [a, b, b], [a, b.replace('128', '127')], [a, b.replace('381', '501')],
                      [a, b.replace('381', '0')], [a, b.replace('active=1', 'active=0')],
                      [a.replace('probes=0', 'probes=1'), b], [a, b.replace('bytes=', 'size=')]):
            with self.assertRaises(ValueError):
                bench.replay_comparison(lines, timing, intervals, 'rotate')

    def test_replay_shader_index_requires_independent_evidence(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        a = 'REPLAY_WORK frame=40 active=0 probes=0 hits=0 uploads=0 bytes=0 shaders=1'
        b = 'REPLAY_WORK frame=56 active=1 probes=109 hits=101 uploads=0 bytes=0 shaders=1'
        self.assertEqual(bench.replay_comparison([a, b], timing, intervals, 'shader-rotate')['fast_wins'], 1)
        self.assertEqual(bench.replay_comparison([b], timing, intervals, 'shaders')['samples'][0]['hits'], 101)
        for lines in ([a], [b], [a, b.replace('101', '0')], [a, b.replace('shaders=1', 'shaders=0')],
                      [a, b.replace('uploads=0 bytes=0', 'uploads=1 bytes=128')]):
            with self.assertRaises(ValueError):
                bench.replay_comparison(lines, timing, intervals, 'shader-rotate')

    def test_opaque_batch_requires_real_continuations_and_verification(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        a = ('REPLAY_WORK frame=40 active=0 probes=0 hits=0 uploads=0 bytes=0 shaders=0 '
             'batch=1 starts=0 checked=0 savedSets=0 longest=0')
        b = ('REPLAY_WORK frame=56 active=1 probes=100 hits=80 uploads=0 bytes=0 shaders=0 '
             'batch=1 starts=15 checked=0 savedSets=480 longest=13')
        self.assertEqual(bench.replay_comparison([a, b], timing, intervals, 'batch-rotate')['fast_wins'], 1)
        verified = b.replace('checked=0', 'checked=80')
        self.assertEqual(bench.replay_comparison([verified], timing, intervals, 'batch', True)['samples'][0]['hits'], 80)
        for before, after in [('hits=80', 'hits=0'), ('starts=15', 'starts=21'), ('480', '220'),
                              ('longest=13', 'longest=1'), ('batch=1', 'batch=0'), ('checked=0', 'checked=3')]:
            with self.assertRaises(ValueError):
                bench.replay_comparison([a, b.replace(before, after)], timing, intervals, 'batch-rotate')
        with self.assertRaises(ValueError):
            bench.replay_comparison([b], timing, intervals, 'batch', True)

    def test_direct_m2_requires_real_continuations_on_top_of_batching(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        common = ' probes=100 hits=80 uploads=0 bytes=0 shaders=0 batch=1 starts=20 checked=0 savedSets=700 longest=14'
        off = 'REPLAY_WORK frame=40 active=0' + common + ' direct=0'
        on = 'REPLAY_WORK frame=56 active=1' + common + ' direct=73'
        self.assertEqual(bench.replay_comparison([off, on], timing, intervals, 'direct-rotate')['fast_wins'], 1)
        verified = on.replace('checked=0', 'checked=80')
        bench.replay_comparison([verified], timing, intervals, 'direct', True)
        for log in ([off], [on], [off, on.replace('direct=73', '')], [off, on.replace('direct=73', 'direct=81')],
                    [off, on.replace('direct=73', 'direct=0')], [off.replace('direct=0', 'direct=2'), on]):
            with self.assertRaises(ValueError):
                bench.replay_comparison(log, timing, intervals, 'direct-rotate')
        with self.assertRaises(ValueError):
            bench.replay_comparison([on], timing, intervals, 'batch')

    def test_complete_model_path_requires_aligned_receiver_and_batch_frames(self):
        receiver = {'mode': 'rotate', 'samples': [
            dict(frame=40, active=0, combined=0, parked=0), dict(frame=56, active=1, combined=80, parked=5)]}
        replay = {'mode': 'direct-rotate', 'samples': [
            dict(frame=40, active=0, probes=0, starts=0), dict(frame=56, active=1, probes=79, starts=4)]}
        bench.check_model_batches(receiver, replay)
        for change in (dict(active=0), dict(frame=57), dict(probes=81), dict(starts=6)):
            with self.assertRaises(ValueError):
                samples = [replay['samples'][0], dict(replay['samples'][1], **change)]
                bench.check_model_batches(receiver, dict(replay, samples=samples))
        with self.assertRaises(ValueError):
            bench.check_model_batches(receiver, dict(replay, mode='batch-rotate'))

    def test_physical_instances_require_fewer_draws_under_the_same_batch(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        def batch(frame, active):
            return (f'REPLAY_WORK frame={frame} active={active} probes=100 hits=80 uploads=0 bytes=0 shaders=0 '
                    'batch=1 starts=20 checked=0 savedSets=700 longest=14')
        off = ('M2_INSTANCES frame=40 active=0 candidates=0 queued=0 batches=0 drained=0 saved=0 peak=0 '
               'verified=0 poses=0 lights=0 failures=0')
        on = ('M2_INSTANCES frame=56 active=1 candidates=40 queued=36 batches=8 drained=4 saved=24 peak=5 '
              'verified=0 poses=0 lights=0 failures=0')
        rows = [batch(40, 0), batch(56, 1), off, on]
        def compare(log):
            return bench.replay_comparison(log, timing, intervals, 'instances-rotate')
        self.assertEqual(compare(rows)['samples'][1]['instances']['saved'], 24)
        direct = [row + ' direct=71' for row in rows[:2]] + rows[2:]
        self.assertEqual([x['direct'] for x in compare(direct)['samples']], [71, 71])
        for bad in (-1, 81):
            with self.assertRaises(ValueError):
                compare([rows[0] + f' direct={bad}', *rows[1:]])
        both = on.replace('candidates=40', 'candidates=100') + ' normalOnly=20'
        self.assertEqual(compare(rows[:-1] + [both])['samples'][1]['instances']['normalOnly'], 20)
        for bad in (-1, 19, 101):
            with self.assertRaises(ValueError):
                compare(rows[:-1] + [both.replace('normalOnly=20', f'normalOnly={bad}')])
        for key in ('saved=24', 'queued=36', 'peak=5', 'batches=8', 'active=1', 'candidates=40'):
            with self.assertRaises(ValueError):
                compare(rows[:-1] + [on.replace(key, key.split('=')[0] + '=0')])
        for bad in (rows[:-1], rows + [on], rows[:-1] + [on.replace('failures=0', 'failures=1')]):
            with self.assertRaises(ValueError):
                compare(bad)
        audit = [rows[1].replace('checked=0', 'checked=80'), on.replace('verified=0', 'verified=32')]
        bench.replay_comparison(audit, timing, intervals, 'instances', True)
        with self.assertRaises(ValueError):
            bench.replay_comparison([audit[0], on], timing, intervals, 'instances', True)

    def test_prepared_receivers_require_actual_submissions(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        a = ('M2_RECEIVER frame=40 active=0 audit=0 materials=0 shadows=0 camera=0 reused=0 '
             'candidates=0 ready=0 combined=0 parked=0 claimed=0 verified=0 failures=0')
        b = ('M2_RECEIVER frame=56 active=1 audit=0 materials=8 shadows=4 camera=7 reused=3 '
             'candidates=6 ready=5 combined=5 parked=5 claimed=3 verified=0 failures=0')
        verified = b.replace('verified=0', 'verified=5')
        c = verified.replace('audit=0', 'audit=1').replace('combined=5 parked=5 claimed=3', 'combined=0 parked=0 claimed=0')
        check = bench.receiver_comparison([verified], timing, intervals, 'verify')
        self.assertEqual(check['samples'][0]['claimed'], 3)
        for bad in (b, verified.replace('claimed=3', 'claimed=6'), verified.replace('reused=3', 'reused=8')):
            with self.assertRaises(ValueError):
                bench.receiver_comparison([bad], timing, intervals, 'verify')
        result = bench.receiver_comparison([a, b], timing, intervals, 'rotate')
        self.assertEqual(result['combined_wins'], 1)
        self.assertEqual(result['combined_ms'], 46.)
        audit = bench.receiver_comparison([c], timing, intervals, 'audit')
        self.assertEqual(audit['samples'][0]['verified'], 5)
        for lines in ([a], [b], [a, b, b], [a, b.replace('failures=0', 'failures=1')],
                      [a, c], [a, b.replace('shadows=4', 'shadows=9')], [a, b.replace('combined=5', 'combined=4')]):
            with self.assertRaises(ValueError):
                bench.receiver_comparison(lines, timing, intervals, 'rotate')
        with self.assertRaises(ValueError):
            bench.receiver_comparison([c.replace('verified=5', 'verified=4')], timing, intervals, 'audit')

    def test_draw_batch_distinguishes_packets_and_backend_savings(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 50. if i < 48 else 46.) for i in range(32, 64)]
        a = 'DRAW_BATCH frame=40 mode=0 ordinary=0 packets=0 joined=0 uploads=0'
        b = 'DRAW_BATCH frame=56 mode=1 ordinary=12 packets=5 joined=7 uploads=8'
        c = 'DRAW_BATCH_REPLAY frame=56 queued=4 failures=0 saved=3 alpha=3'
        info = bench.draw_batch_comparison([a, b, c], timing, intervals, 'rotate')
        self.assertEqual(info['control_ms'], 50.)
        self.assertEqual(info['packed_ms'], 46.)
        self.assertEqual(info['producer'][-1]['joined'], 7)
        self.assertEqual(info['replay'][0]['saved'], 3)
        for bad in ([a, c], [a, b], [a, b, c, c], [a, b, c.replace('failures=0', 'failures=1')],
                    [a, b.replace('joined=7', 'joined=6'), c], [a, b.replace('mode=1', 'mode=0'), c],
                    [a, b, c.replace('frame=56', 'frame=64')], [a, b, c.replace('queued=4', 'queued=2')]):
            with self.assertRaises(ValueError):
                bench.draw_batch_comparison(bad, timing, intervals, 'rotate')

    def test_packed_physical_issues_require_actual_raw_submissions(self):
        off = dict(frame=8, scalarIssues=200, paletteIssues=0, batches=0, drained=0, candidates=0, saved=0)
        on = dict(frame=24, scalarIssues=160, paletteIssues=10, batches=8, drained=2, candidates=40, saved=30)
        def compare(*rows):
            return bench.packed_instance_issues({'samples': [{'instances': r} for r in rows]}, 'rotate')
        result = compare(off, on)
        self.assertEqual(result['control']['mean_issues'], 200)
        self.assertEqual(result['packed']['mean_issues'], 170)
        for rows in [(off,), (on,), (dict(off, candidates=1), on), (off, dict(on, paletteIssues=9)),
                     (off, dict(on, scalarIssues=0)), (off, dict(on, frame=56))]:
            with self.assertRaises(ValueError):
                compare(*rows)

    def test_draw_packets_keep_logical_counts_and_both_cpu_clocks(self):
        timing = {'first_present': 64, 'last_present': 127}
        intervals, lines, commands = [], [], 0
        for i in range(64, 128):
            active = int(16 <= i % 64 < 48)
            commands += 100 - 80 * active
            intervals.append((i, 51 - active))
            lines.extend([f'DRAW_PACKET frame={i} mode={active} commands={commands} packets={active*10} '
                          f'ops={active*90} rows={active*20} indexed={active*18} quads={active*3} uploads={active*2}',
                          f'PACKET_CPU frame={i} thread=game ticks={i*480000} cycles={i*1000}',
                          f'PACKET_CPU frame={i} thread=replay ticks={i*450000} cycles={i*2000}'])
        result = bench.draw_packet_comparison(lines, timing, intervals, 'rotate')
        self.assertEqual(result['control']['queue_records'], 100)
        self.assertEqual(result['packed']['queue_records'], 20)
        self.assertEqual(result['packed']['logical_commands'], 100)
        self.assertEqual(result['packed']['game_cpu_ms'], 48)
        self.assertEqual(result['packed']['replay_cpu_ms'], 45)
        self.assertEqual(result['packed']['frames'], 20)
        self.assertEqual(result['packed']['frame_ms'], 50)
        self.assertEqual(bench.draw_packet_comparison(lines[48:51], timing, intervals, 'packed')['mean_merged'], 80)
        for bad in (lines[1:], lines[:-1], lines + lines[:1], [lines[0].replace('mode=0', 'mode=1')] + lines[1:],
                    [line.replace('ops=90', 'ops=500') for line in lines]):
            with self.assertRaises(ValueError):
                bench.draw_packet_comparison(bad, timing, intervals, 'rotate')

    def test_split_cpu_sets_require_disjoint_report(self):
        split = 'CSTREAM preferred L3 mask=0xfff scope=process-default laneMask=0x5000'
        shared = 'CSTREAM preferred L3 mask=0xffff scope=process-default laneMask=0x0'
        self.assertEqual(bench.cache_placement_evidence([split, split], 'split')['lane_mask'], '0x5000')
        self.assertEqual(bench.cache_placement_evidence([shared], 'shared')['worker_mask'], '0xffff')
        replay = shared.replace('laneMask=0x0', 'laneMask=0xfffc')
        self.assertEqual(bench.cache_placement_evidence([replay], 'replay')['lane_mask'], '0xfffc')
        non_adjacent = replay.replace('0xfffc', '0x7ffe')
        self.assertEqual(bench.cache_placement_evidence([non_adjacent], 'replay')['lane_mask'], '0x7ffe')
        for bad in [shared, split, replay.replace('0xfffc', '0xffff'), replay.replace('0xfffc', '0xfff8'),
                    replay.replace('0xfffc', '0x1fffc'), replay.replace('0xfffc', '0xfff9')]:
            with self.assertRaises(ValueError):
                bench.cache_placement_evidence([bad], 'replay')
        with self.assertRaises(ValueError):
            bench.cache_placement_evidence([replay], 'shared')
        for lines in ([], [shared], [shared, split], [split.replace('5000', '4000')],
                      [split.replace('5000', '4001')], [split.split(' laneMask')[0]]):
            with self.assertRaises(ValueError):
                bench.cache_placement_evidence(lines, 'split')
        with self.assertRaises(ValueError):
            bench.cache_placement_evidence([split], 'shared')

    def test_cpu_simd_ceiling_requires_report(self):
        report = 'CPU SIMD available=avx2 selected=avx'
        self.assertEqual(bench.simd_evidence([report], 'avx')['selected'], 'avx')
        for cap in ('auto', 'avx2'):
            self.assertEqual(bench.simd_evidence([report.replace('avx2', 'avx')], cap)['selected'], 'avx')
        self.assertEqual(bench.simd_evidence(['CPU SIMD available=avx2 selected=sse2'], 'baseline')['selected'], 'sse2')
        for lines in ([], [report], [report + '2', report], [report + '2 unexpected']):
            with self.assertRaises(ValueError):
                bench.simd_evidence(lines, 'auto')

    def test_engine_comparison_requires_actual_client_paths(self):
        self.assertEqual(len(bench.engine_overrides('original')), 6)
        self.assertEqual(bench.engine_overrides('step-off'), {'NORTHLIGHT_PARTICLE_STEP': '0'})
        self.assertEqual(bench.engine_overrides('optimized'), {})
        for mode in ('original', 'step-off', 'optimized', 'step-audit'):
            settings = bench.engine_overrides(mode)
            lines = []
            for name, flag in bench.ENGINE_SWITCHES.items():
                enabled = settings.get(flag) != '0'
                state = 'active' if enabled else 'disabled'
                marker = f'packedGrid={int(enabled)}' if name == 'CROWD lighting' else f'status={state}'
                lines.append(f'{name} {marker} runtime-only=1')
            if mode == 'step-audit':
                with self.assertRaises(ValueError):
                    bench.engine_evidence(lines, mode)
                lines.append('PARTICLE_STEP pairs=123 particles=400 expired=2 mismatches=0')
                with self.assertRaises(ValueError):
                    bench.engine_evidence(lines + [lines[-1].replace('mismatches=0', 'mismatches=1')], mode)
            result = bench.engine_evidence(lines, mode)
            self.assertEqual(result['active']['M2 particle step'], mode in ('optimized', 'step-audit'))
            with self.assertRaises(ValueError):
                bench.engine_evidence(lines[1:], mode)

    def test_particle_heads_require_real_work_and_complete_controls(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 51. if i < 48 else 48.) for i in range(32, 64)]
        a = 'PARTICLE_HEADS frame=47 paired=0 particles=0 eligible=80 frames=13 elapsedNs=663000000 waitNs=13000000'
        b = 'PARTICLE_HEADS frame=63 paired=1 particles=38 eligible=81 frames=13 elapsedNs=650000000 waitNs=26000000'
        report = bench.particle_head_comparison([a, b], timing, intervals)
        self.assertEqual((report['control_ms'], report['paired_ms'], report['paired_wins']), (51., 48., 1))
        self.assertEqual((report['control_work_ms'], report['paired_work_ms'], report['work_wins']), (50., 48., 1))
        for lines in ([a], [b], [a, b, b], [a, b.replace('38', '0')], [a.replace('particles=0', 'particles=2'), b],
                      [a, b.replace('81', '5')], [a, b.replace('frames=13', 'frames=14')],
                      [a, b.replace('26000000', '660000000')]):
            with self.assertRaises(ValueError):
                bench.particle_head_comparison(lines, timing, intervals)
        self.assertEqual(bench.engine_overrides('heads-rotate'), {'NORTHLIGHT_PARTICLE_QUADS': 'rotate'})
        self.assertEqual(bench.engine_overrides('heads-audit'), {'NORTHLIGHT_PARTICLE_QUADS': 'audit'})
        on = [name + (' packedGrid=1 ' if name == 'CROWD lighting' else ' status=active ')
              for name in bench.ENGINE_SWITCHES]
        row = 'M2 particles calls=50 mismatches=0 headCalls=24 paired=22 scalarNs=46.5 pairedNs=30.5'
        self.assertEqual(bench.engine_evidence(on + [row], 'heads-audit')['cumulative']['paired'], '22')
        for bad in ('', row.replace('mismatches=0', 'mismatches=1'), row.replace('paired=22', 'paired=0'),
                    row.replace('paired=22', 'paired=26'), row.replace('46.5', 'nan')):
            with self.assertRaises(ValueError):
                bench.engine_evidence(on + [bad], 'heads-audit')

    def test_geometry_handoff_requires_both_lanes_and_checked_bytes(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 54. if i < 48 else 52.) for i in range(32, 64)]

        def sample(frame, game, audit=False):
            active = int(audit or bool(frame & 16))
            return (f'GEOMETRY_SHARE frame={frame} producer={int(game)} active={active} audit={int(audit)} '
                    f'refs={active * 5} bytes={active * 1000} inlineSaved={active * 180} '
                    f'loans={active * 4} shared={active * 800} checked={int(audit) * 750} errors=0 '
                    'restored=0 demand=0 elapsedNs=650000000 waitNs=13000000')

        lines = [sample(f, g) for f in (47, 63) for g in (True, False)]
        trial = bench.geometry_comparison(lines, timing, intervals, 'rotate')
        self.assertEqual((trial['control_ms'], trial['shared_ms'], trial['shared_wins']), (54., 52., 1))
        self.assertEqual([s['work_ms'] for s in trial['samples']], [49., 49.])
        for invalid in [lines[:3], lines + lines[:1], lines[:3] + [lines[3].replace('800', '1400')],
                        lines[:3] + [lines[3].replace('errors=0', 'errors=1')]]:
            with self.assertRaises(ValueError):
                bench.geometry_comparison(invalid, timing, intervals, 'rotate')
        audit = [sample(f, g, True) for f in (47, 63) for g in (True, False)]
        self.assertEqual(len(bench.geometry_comparison(audit, timing, intervals, 'audit')['samples']), 2)
        with self.assertRaises(ValueError):
            bench.geometry_comparison([s.replace('checked=750', 'checked=0') for s in audit], timing, intervals, 'audit')

    def test_fused_uploads_are_independent_of_replay_and_strictly_paired(self):
        rows = [f'M2_UPLOADS frame={frame} active={active} copies={active} bytes={active * 64}'
                for frame, active in ((72, 0), (88, 1), (104, 1), (120, 0))]
        timing = dict(first_present=64, last_present=127)
        times = [(i, 2 if 80 <= i < 112 else 3) for i in range(64, 128)]
        result = bench.upload_comparison(rows, timing, times, 'rotate')
        self.assertEqual(result['cycles'], [dict(first=64, control_ms=3, fused_ms=2)])
        self.assertEqual((result['copies'], result['bytes']), (2, 128))
        for bad in (rows[:-1], rows + rows[:1], [rows[0].replace('active=0', 'active=1'), *rows[1:]],
                    [rows[0], rows[1].replace('bytes=64', 'bytes=63'), *rows[2:]]):
            with self.assertRaises(ValueError):
                bench.upload_comparison(bad, timing, times, 'rotate')
        with self.assertRaises(ValueError):
            bench.upload_comparison(rows, timing, times[1:], 'rotate')
        with self.assertRaises(ValueError):
            bench.upload_comparison(rows, timing, times, 'on')

    def test_device_release_checks_every_private_dxvk_device(self):
        rows = ['DEVICE lifetime event=create id=1 live=1 tick=102',
                'DEVICE lifetime event=destroy-begin id=1 tick=215',
                'DEVICE lifetime event=destroy-end id=1 live=0 backendReleaseCount=0 tick=216']
        other = [s.replace('id=1', 'id=2') for s in rows]
        self.assertEqual(bench.device_release_evidence(rows + ['FRAME interval'] + other),
                         {'released': [1, 2], 'live': 0, 'backend_references': 0})
        for bad in ([], rows[:-1], rows[1:], rows[:1] + rows[2:], rows + rows, rows + other[:1],
                    rows[:-1] + [rows[-1].replace('live=0', 'live=1')],
                    rows[:-1] + [rows[-1].replace('backendReleaseCount=0', '')],
                    rows + other[:-1] + [other[-1].replace('backendReleaseCount=0', 'backendReleaseCount=3')]):
            with self.assertRaises(ValueError):
                bench.device_release_evidence(bad)

    def test_exact_capture_audit_needs_both_paths_for_the_whole_window(self):
        timing = {'first_present': 15, 'last_present': 31}
        rows = [f'{prefix} frame={i} active=1 {name}=5 checked=5 errors=0'
                for prefix, name in (('M2_INDEX_BUDGET', 'predicted'), ('PARTICLE_MATERIAL', 'planned'))
                for i in (15, 31)]
        proof = bench.capture_audit_evidence(rows, timing)
        self.assertEqual(proof['M2_INDEX_BUDGET'], {'samples': 2, 'checked': 10})
        self.assertEqual(proof['PARTICLE_MATERIAL'], proof['M2_INDEX_BUDGET'])
        for bad in (rows[1:], rows[:-1], rows + rows[:1],
                    [r.replace('checked=5', 'checked=4') for r in rows],
                    [r.replace('errors=0', 'errors=1') for r in rows],
                    [r.replace('=5', '=0') for r in rows]):
            with self.assertRaises(ValueError):
                bench.capture_audit_evidence(bad, timing)

    def test_emitter_group_comparison_requires_matching_live_results(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 51. if i < 48 else 48.) for i in range(32, 64)]
        prefix = ('PARTICLE_GROUPS frames=13 eligible=80000 elapsedNs=650000000 waitNs=26000000 '
                  'audit=0 verified=0 errors=0 animationNs=65000000 motionVerified=0 ')
        a = prefix + 'frame=47 parallel=0 prepared=0 offloaded=0 waves=0 emitters=0 geometryNs=65000000 motion=0 motionWorkers=0'
        b = prefix + 'frame=63 parallel=1 prepared=68000 offloaded=51000 waves=5 emitters=2500 geometryNs=26000000 motion=4000 motionWorkers=2300'
        trial = bench.producer_comparison([a, b], timing, intervals, lights=False, groups=True)
        self.assertEqual([x['geometry_ms'] for x in trial['samples']], [5., 2.])
        for bad in ('', b.replace('51000', '0'), b.replace('68000', '90000'), b.replace('errors=0', 'errors=1'),
                    b.replace('waves=5', 'waves=0'), b.replace('geometryNs=26000000', 'geometryNs=0')):
            with self.assertRaises(ValueError):
                bench.producer_comparison([a, bad], timing, intervals, lights=False, groups=True)
        on = [name + (' packedGrid=1 ' if name == 'CROWD lighting' else ' status=active ')
              for name in bench.ENGINE_SWITCHES] + ['M2 emitter groups status=active motion=1 ']
        row = b.replace('audit=0 verified=0', 'audit=1 verified=68000')
        row = row.replace('motionVerified=0', 'motionVerified=4000')
        self.assertEqual(bench.engine_overrides('pipeline-audit'), {'NORTHLIGHT_PARTICLE_GROUPS': 'pipeline-audit'})
        pipeline = row.replace('offloaded=51000', 'offloaded=68000') + ' pipeline=1 frozen=72000 late=15'
        proof = bench.engine_evidence(on + [pipeline], 'pipeline-audit')
        self.assertEqual((proof['frozen'], proof['verified'], proof['late_lists']), (72000, 68000, 15))
        for bad in (row, pipeline.replace('frozen=72000', 'frozen=5'), pipeline.replace('offloaded=68000', 'offloaded=0'),
                    pipeline.replace('pipeline=1', 'pipeline=0'), pipeline.replace('verified=68000', 'verified=0')):
            with self.assertRaises(ValueError):
                bench.engine_evidence(on + [bad], 'pipeline-audit')
        check = bench.engine_evidence(on + [row], 'groups-audit')
        self.assertEqual((check['verified'], check['motion_verified']), (68000, 4000))
        for bad in ('', row.replace('verified=68000', 'verified=0'), row.replace('51000', '0'),
                    row.replace('motionVerified=4000', 'motionVerified=3999'), row.replace('2300', '0'),
                    row.replace('errors=0', 'errors=1')):
            with self.assertRaises(ValueError):
                bench.engine_evidence(on + [bad], 'groups-audit')

    def test_parallel_light_comparisons_require_workers_and_matching_banks(self):
        timing = {'first_present': 32, 'last_present': 63}
        intervals = [(i, 51. if i < 48 else 48.) for i in range(32, 64)]
        a = 'M2_LIGHT_WORK frame=47 parallel=0 roots=800 prepared=0 offloaded=0 frames=13 elapsedNs=663000000 waitNs=13000000 lightNs=52000000'
        b = 'M2_LIGHT_WORK frame=63 parallel=1 roots=810 prepared=700 offloaded=620 frames=13 elapsedNs=650000000 waitNs=26000000 lightNs=13000000'
        trial = bench.producer_comparison([a, b], timing, intervals, lights=True)
        self.assertEqual((trial['control_ms'], trial['parallel_ms'], trial['parallel_work_ms']), (51., 48., 48.))
        self.assertEqual([x['light_ms'] for x in trial['samples']], [4., 1.])
        for bad in ('', b.replace('620', '0'), b.replace('700', '811'), b.replace('13000000', '0')):
            with self.assertRaises(ValueError):
                bench.producer_comparison([a, bad], timing, intervals, lights=True)
        self.assertEqual(bench.engine_overrides('lights-rotate'), {'NORTHLIGHT_CROWD_LIGHTS': 'rotate'})
        self.assertEqual(bench.engine_overrides('lights-audit'), {'NORTHLIGHT_CROWD_LIGHTS': 'parallel-audit'})
        on = [name + (' packedGrid=1 ' if name == 'CROWD lighting' else ' status=active ')
              for name in bench.ENGINE_SWITCHES]
        row = 'M2_LIGHT_AUDIT checks=88 mismatches=0 candidates=88000 forwarded=960 offloaded=66'
        self.assertEqual(bench.engine_evidence(on + [row], 'lights-audit')['cumulative']['checks'], '88')
        with self.assertRaises(ValueError):
            bench.engine_evidence(on + [row, 'M2_LIGHT_AUDIT_FAILED native banks differ'], 'lights-audit')
        for bad in ('', row.replace('mismatches=0', 'mismatches=1'), row.replace('66', '0')):
            with self.assertRaises(ValueError):
                bench.engine_evidence(on + [bad], 'lights-audit')

    def test_material_run_comparison_checks_reuse_and_restoration(self):
        intervals = [(i, 80 if i % 16 < 3 else 25 if i % 32 >= 16 else 27) for i in range(13, 105)]
        timing = dict(first_present=13, last_present=104)
        a = 'MATERIAL_RUN frame=38 parked=100 reused=50 samplerReuses=75 failures=0'
        b = 'MATERIAL_RUN frame=69 parked=180 reused=125 samplerReuses=205 failures=0'
        result = bench.material_run_comparison([a, b], timing, intervals)
        self.assertEqual(result, dict(pairs=2, intervals_per_arm=26, control_ms=27, retained_ms=25,
                                      retained_wins=2, parked=80, reused=75, sampler_reuses=130, restore_failures=0))
        for rows in ([], [a], [b, a], [a, b.replace('69', '105')], [a, b.replace('failures=0', 'failures=1')],
                     [a, b.replace('125', '50')], [a, b.replace('125', '200')]):
            with self.assertRaises(ValueError):
                bench.material_run_comparison(rows, timing, intervals)

    def test_m2_admission_requires_complete_offscreen_evidence(self):
        intervals = [(i, 80 if i % 16 < 3 else 25 if i % 32 >= 16 else 27) for i in range(13, 105)]
        self.assertEqual(bench.m2_admission_pairs(intervals), dict(
            pairs=2, intervals_per_arm=26, control_ms=27, skip_ms=25, skip_wins=2))
        for bad in ([], intervals[:15], intervals + [intervals[0]], intervals[:25] + intervals[26:]):
            with self.assertRaises(ValueError):
                bench.m2_admission_pairs(bad)
        host = 'OFFSCREEN private client hidden HAL host ready=1'
        row = 'M2_ADMISSION frame=15 active=0 proposed=4 skipped=0 refused=3 other=1 conflicts=0'
        control = 'M2_ADMISSION frame=15 active=0 proposed=0 skipped=0 refused=0 other=0 conflicts=0'
        skip = 'M2_ADMISSION frame=16 active=1 proposed=4 skipped=4 refused=0 other=0 conflicts=0'
        verify = dict(first_present=15, last_present=15)
        pair = dict(first_present=15, last_present=16)
        self.assertEqual(bench.m2_admission_report([host, row], verify, 'verify')['total']['refused'], 3)
        summary = bench.m2_admission_report([host, control, skip], pair, 'rotate')
        self.assertEqual(summary['total']['active_frames'], 1)
        self.assertEqual(summary['total']['skipped'], 4)
        for lines in ([row], [host], [host, row, row], [host, control], [host, row.replace('refused=3', 'refused=2')],
                      [host, row.replace('active=0', 'active=1')], [host, row.replace('conflicts=0', 'conflicts=1')],
                      [host, row.replace('other=1', '')], [host, row.replace('skipped=0', 'skipped=1')]):
            with self.assertRaises(ValueError):
                bench.m2_admission_report(lines, verify, 'verify')
        with self.assertRaises(ValueError):
            bench.m2_admission_report([host, skip], pair, 'rotate')

    def test_m2_pages_requires_exact_verification_and_real_draws(self):
        host = 'OFFSCREEN private client hidden HAL host ready=1'
        base = 'M2_PAGE frame=15 active=0 packets=12 draws=10 planned=0 verified=0 batched=0 pages=0 hits=0 uploads=0 errors=0 weighted=0'
        verify = base.replace('planned=0 verified=0', 'planned=6 verified=6').replace('weighted=0', 'weighted=4')
        batch = 'M2_PAGE frame=16 active=1 packets=12 draws=7 planned=6 verified=0 batched=5 pages=2 hits=1 uploads=1 errors=0 weighted=3'
        one = dict(first_present=15, last_present=15)
        pair = dict(first_present=15, last_present=16)
        self.assertEqual(bench.m2_page_report([host, verify], one, 'verify')['control']['verified'], 6)
        self.assertEqual(bench.m2_page_report([host, base, batch], pair, 'rotate')['trial']['draws'], 7)
        for bad in ([verify], [host], [host, verify, verify], [host, base], [host, verify.replace('weighted=4', 'weighted=7')],
                    [host, verify.replace('verified=6', 'verified=5')], [host, verify.replace('errors=0', 'errors=1')]):
            with self.assertRaises(ValueError):
                bench.m2_page_report(bad, one, 'verify')
        for bad in ([host, batch], [host, base, batch.replace('pages=2', 'pages=3')],
                    [host, base, batch.replace('hits=1', 'hits=3')]):
            with self.assertRaises(ValueError):
                bench.m2_page_report(bad, pair, 'rotate')

    def test_m2_pose_requires_exact_reference_and_offscreen_evidence(self):
        host = 'OFFSCREEN private client hidden HAL host ready=1'
        row = 'M2_POSE frame=15 active=0 offered=4 compared=3 unknown=1 conflicts=0 reused=0 failed=0'
        control = 'M2_POSE frame=15 active=0 offered=0 compared=0 unknown=0 conflicts=0 reused=0 failed=0'
        reuse = 'M2_POSE frame=16 active=1 offered=4 compared=0 unknown=0 conflicts=0 reused=4 failed=0'
        verify = dict(first_present=15, last_present=15)
        pair = dict(first_present=15, last_present=16)
        self.assertEqual(bench.m2_pose_report([host, row], verify, 'verify')['total']['compared'], 3)
        retried = bench.m2_pose_report([host, row + ' recovered=2'], verify, 'verify')
        self.assertEqual(retried['total']['recovered'], 2)
        with self.assertRaises(ValueError):
            bench.m2_pose_report([host, row + ' recovered=4'], verify, 'verify')
        self.assertEqual(bench.m2_pose_report([host, control, reuse], pair, 'rotate')['total']['reused'], 4)
        for bad in ([row], [host], [host, row, row], [host, control], [host, row.replace('unknown=1', 'unknown=2')],
                    [host, row.replace('compared=3 unknown=1', 'compared=0 unknown=4')],
                    [host, row.replace('failed=0', 'failed=1')], [host, row.replace('conflicts=0', 'conflicts=1')]):
            with self.assertRaises(ValueError):
                bench.m2_pose_report(bad, verify, 'verify')
        for bad in ([host, reuse], [host, row, reuse], [host, control, reuse.replace('reused=4', 'reused=3')]):
            with self.assertRaises(ValueError):
                bench.m2_pose_report(bad, pair, 'rotate')

    def test_opaque_models_require_exact_submission_counts(self):
        host = 'OFFSCREEN private client hidden HAL host ready=1'
        row = 'M2_PACKET frame=16 active=0 proposed=7 verified=7 direct=0 conflicts=0'
        window = dict(first_present=16, last_present=16)
        self.assertEqual(bench.model_packet_report([host, row], window, 'verify')['total']['verified'], 7)
        direct = row.replace('active=0', 'active=1').replace('verified=7 direct=0', 'verified=0 direct=7')
        self.assertEqual(bench.model_packet_report([host, direct], window, 'submit')['total']['direct'], 7)
        control = 'M2_PACKET frame=15 active=0 proposed=0 verified=0 direct=0 conflicts=0'
        pair = dict(first_present=15, last_present=16)
        self.assertEqual(bench.model_packet_report([host, control, direct], pair, 'rotate')['total']['active_frames'], 1)
        with self.assertRaises(ValueError):
            bench.model_packet_report([host, control, direct.replace('active=1', 'active=0')], pair, 'rotate')
        for rows in ([row], [host], [host, row, row], [host, direct], [host, row.replace('conflicts=0', 'conflicts=1')],
                     [host, row.replace('verified=7', 'verified=6')]):
            with self.assertRaises(ValueError):
                bench.model_packet_report(rows, window, 'verify')

    def test_combined_crowd_probe_is_private_and_isolated(self):
        argv = ['benchmark_gameplay.py', '--case', 'x86-native', '--output', 'unused',
                '--scene', 'crowd128', '--resolution', '3840x2160', '--effects', '1',
                '--profile-crowd-pipeline', 'run']
        for extra in ([], ['--desktop', 'private', '--render-profile'],
                      ['--desktop', 'private', '--profile-crowd-entry', 'verify'],
                      ['--desktop', 'private', '--profile-m2-pages', 'batch']):
            with (self.subTest(extra=extra), patch.object(sys, 'argv', argv + extra),
                  patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                with self.assertRaises(SystemExit) as error:
                    bench.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn('--profile-crowd-pipeline', stderr.getvalue())

    def test_crowd_plan_requires_matching_queries_and_pose_transfers(self):
        timing = dict(first_present=101, last_present=131)
        entry = 'CROWD_ENTRY frame=107 queries=2 issued=6 retained=1'
        plan = 'CROWD_PLAN frame=107 batches=1 sharedRoots=3 removedRects=2 poseTransfers=1 seededBounds=4'
        report = bench.crowd_plan_report([plan, entry, plan.replace('107', '100')], timing)
        self.assertEqual(report['removed_fraction'], 2 / 6)
        self.assertEqual(report['total']['poseTransfers'], 1)
        self.assertEqual(report['total']['seededBounds'], 4)
        edge = plan + ' projected=5 edgeBoxes=3 edgeHits=2'
        self.assertEqual(bench.crowd_plan_report([entry, edge], timing)['total']['edgeHits'], 2)
        for bad in (edge.replace('edgeHits=2', 'edgeHits=4'), edge.replace('projected=5', 'projected=2'),
                    edge.replace(' edgeHits=2', '')):
            with self.assertRaises(ValueError):
                bench.crowd_plan_report([entry, bad], timing)
        for rows in ([], [entry], [plan], [entry, plan, plan], [entry, plan.replace('107', '108')],
                     [entry, plan.replace('batches=1', 'batches=0')],
                     [entry, plan.replace('removedRects=2', 'removedRects=5')],
                     [entry, plan.replace('poseTransfers=1', 'poseTransfers=2')],
                     [entry, plan.replace('sharedRoots=3', 'sharedRoots=-1')],
                     [entry, plan.replace('poseTransfers=1', '')]):
            with self.assertRaises(ValueError):
                bench.crowd_plan_report(rows, timing)

    def test_early_crowd_requires_current_frame_verification(self):
        timing = dict(first_present=101, last_present=131)
        line = ('CROWD_EARLY frame=101 eligible=80 sampled=10 captured=4 bounded=7 projected=6 '
                'issued=6 ready=5 hidden=4 contained=4 candidates=3 verified=3 visible=0 unknown=0 '
                'errors=0 original=10 zero=7 projectedZero=4 queries=6 issueNs=100000 checkNs=300000 repeated=1')
        result = bench.early_crowd_visibility([line.replace('frame=101', 'frame=100'), line], timing)
        self.assertEqual(result['sampled_frames'], 1)
        self.assertEqual(result['verified_fraction'], .3)
        self.assertEqual(result['mean_issue_ms'], .1)
        spell = line.replace('original=10', 'original=9') + ' deferred=1 deferredProposals=1'
        self.assertEqual(bench.early_crowd_visibility([spell], timing)['total']['deferredProposals'], 1)
        for invalid in (spell.replace('original=9', 'original=10'), spell.replace('verified=3', 'verified=2'),
                        spell.replace('deferredProposals=1', 'deferredProposals=2'), spell.replace('hidden=4', 'hidden=3')):
            with self.assertRaises(ValueError):
                bench.early_crowd_visibility([invalid], timing)
        group = line.replace('CROWD_EARLY', 'CROWD_PACKED').replace('queries=6', 'queries=1')
        packed = bench.early_crowd_visibility([line, group], timing, packed=True)
        self.assertEqual(packed['mean_query_count'], 1)
        with self.assertRaises(ValueError):
            bench.early_crowd_visibility([group.replace('issued=6', 'issued=9')], timing, packed=True)
        for rows in ([], [line, line], [line.replace('visible=0', 'visible=1')],
                     [line.replace('verified=3', 'verified=2')], [line.replace('ready=5', 'ready=3')],
                     [line.replace('unknown=0', 'unknown=1')], [line.replace('contained=4', 'contained=2')],
                     [line.replace('original=10', 'original=0')], [line.replace('errors=0', 'errors=1')]):
            with self.assertRaises(ValueError):
                bench.early_crowd_visibility(rows, timing)

    def test_crowd_workload_keeps_warmup_budgets_and_only_timed_draw_samples(self):
        timing = dict(first_present=120, last_present=360)
        rows = ['SHADOW experiment actorShadowRadius=40',
                'MATERIAL_M2_FUSION frame=0 candidates=3 fused=3',
                'AUTONORMAL_BUDGET frame=60 oldMiB=256 newMiB=192',
                'MATERIAL_M2_FUSION frame=120 candidates=2000 fused=1923',
                'CPUBUDGET level 2 -> 3 smoothed=4.5 budget=3 radius=12 changes=3',
                'AUTONORMAL_BUDGET frame=180 oldMiB=192 newMiB=96',
                'MATERIAL_M2_FUSION frame=240 candidates=2 fused=3',
                'MATERIAL_M2_FUSION frame=240 candidates=invalid',
                'MATERIAL_M2_FUSION frame=360 candidates=9557 fused=9557',
                'CPUBUDGET level 3 -> 2 radius=20',
                'MATERIAL_M2_FUSION frame=480 candidates=17 fused=13']
        samples = bench.crowd_workload_samples(rows, timing)
        self.assertEqual(samples, [
            dict(frame=120, candidates=2000, fused=1923, last_shadow_radius_yards=40, last_normal_budget_mib=192),
            dict(frame=360, candidates=9557, fused=9557, last_shadow_radius_yards=12, last_normal_budget_mib=96)])
        self.assertIsNone(bench.crowd_workload_samples([rows[3]], timing)[0]['last_shadow_radius_yards'])
        self.assertEqual(bench.crowd_workload_samples([], timing), [])

    def test_crowd_recovery_needs_recent_dalaran_gi_and_both_shadow_sources(self):
        measure = bench.stress_route.crowd_effects
        intervals = [(frame, 25.) for frame in range(100, 200)]
        eye = ','.join(map(str, fixture.spawn_for('crowd')[:3]))
        good = f'STRESS_RENDER frame=192 map=Northrend eye={eye} gi=1 shadows=1 actors=1'
        self.assertEqual(measure([good.replace('Northrend', '"Northrend"')], intervals)['missing_at_end'], [])
        for logged in ('Stratholme Raid', '"Stratholme Raid"'):
            row = bench.stress_route.fields(good.replace('Northrend', logged))
            self.assertTrue(bench.stress_route.at_scene(row, 'Stratholme Raid', fixture.spawn_for('crowd')))
            self.assertFalse(bench.stress_route.at_scene(row, 'Stratholme', fixture.spawn_for('crowd')))
        old = good.replace('192 ', '104 ')
        ignored = [good.replace('Northrend', 'Azeroth'), good.replace(eye, '0,0,0'),
                   good.replace(eye, 'nan,0,0'), good.replace('192 ', '199 '), good.replace('192 ', '99 ')]
        self.assertEqual(measure([old, good], intervals)['missing_at_end'], [])
        for rows in [ignored, [old, *ignored]]:
            report = measure(rows, intervals)
            self.assertEqual(report['missing_at_end'], ['GI', 'shadows', 'actors'])
        failed = good.replace('actors=1', 'actors=0')
        result = measure([old, failed, *ignored], intervals)
        self.assertEqual(result['missing_at_end'], ['actors'])
        self.assertEqual(result['gameplay_effects']['actors']['active_pct'], 50)
        self.assertEqual(result['last_scene_witness_before_end_ms'], 200)

    def test_native_stress_requires_separate_equipped_dalaran_window(self):
        args = Namespace(case='x86-native', scene=['stress-route'], present_intervals=False, effects=None)
        with patch.object(bench, 'attempt', side_effect=['route', 'equipped']) as run:
            self.assertEqual(bench.run_scenes(args), ['route', 'equipped'])
        crowd, scene = run.call_args.args
        self.assertEqual((scene, crowd.scene, crowd.effects), ('crowd128', ['crowd128'], 1))
        self.assertTrue(crowd.present_intervals and crowd.stress_crowd)
        self.assertFalse(args.present_intervals)
        for case, scene in [('x86-dxvk', 'stress-route'), ('x86-native', 'crowd128')]:
            with patch.object(bench, 'attempt', return_value=scene):
                self.assertEqual(bench.run_scenes(Namespace(case=case, scene=[scene])), [scene])
        bench.check_stress_crowd(dict(effects_enabled=True, worst_ms=31), 31)
        for enabled, limit in [(False, None), (True, 30)]:
            with self.assertRaises(ValueError):
                bench.check_stress_crowd(dict(effects_enabled=enabled, worst_ms=31), limit)

    def test_complete_ordered_route_with_distinct_crowd_and_transfers(self):
        stress = bench.stress_route
        ticks = iter(range(0, 1000_000_000_000, 4_000_000_000))
        commands, chat, logs = [], [], StringIO()
        route = stress.Session(lambda op, data: commands.append((op, data)), chat.append, self.assets(), 2)
        self.assertEqual((len(stress.route(1)), len(stress.route(2))), (11, 21))
        self.assertEqual([stop.scene for stop in route.route if not stop.crowded],
                         [fixture.THRONE, fixture.THRONE])
        self.assertEqual(sum(stop.scene == fixture.STORMWIND for stop in route.route), 2)
        with patch.object(fixture, 'benchmark_clock_ns', side_effect=lambda: next(ticks)), patch('sys.stdout', logs):
            for visit, stop in enumerate(stress.route(2)):
                before = len(commands)
                route.arrive()
                count = 0 if stop.scene == fixture.THRONE else 128
                self.assertEqual(len(route.actors), count)
                self.assertEqual(len({entry[2]['model'] for entry in route.actors.values()}), count)
                self.assertEqual(len({entry[2]['weapon'] for entry in route.actors.values()}), count)
                self.assertEqual([op for op, _ in commands[before:]], [0x042, 0x2F4, *([0x0A9] * (4 if count else 0))])
                self.assertEqual(chat[-1], f'NorthlightStressReady:{visit}')
                if count:
                    first = next(iter(route.actors))
                    route.query(first)
                    self.assertEqual((commands[-1][0], struct.unpack_from('<I', commands[-1][1])[0]), (0x061, first))
                else:
                    self.assertEqual((stop.name, stop.minute, stop.weather), ('stormwind-throne', 720, 'clear'))
                    self.assertTrue({'GI', 'shadows'} <= set(stop.targets))
                route.message(f'stress:{visit}:right')
                self.assertEqual(route.phase, 1)
                for phase in stress.PHASES[1:]:
                    route.message(f'stress:{visit}:{phase}')
                if visit < len(route.route)-1:
                    self.assertTrue(route.pending)
                    if not stress.needs_world_port(stop, route.stop):
                        self.assertEqual(commands[-1][0], 0x0C7)
                    else:
                        self.assertEqual([op for op, _ in commands[-2:]], [0x03F, 0x03E])
        events = logs.getvalue().splitlines()
        result = stress.phase_markers(events, 2, self.assets())
        self.assertEqual(result[-1][0], stress.STOPS[-1])
        throne = next(i for i, stop in enumerate(route.route) if stop.scene == fixture.THRONE)
        self.assertEqual(result[throne][3], 0)
        with self.assertRaisesRegex(ValueError, 'NPC query'):
            stress.phase_markers([line.replace(f'STRESS_NAMES visit={throne} count=0',
                                               f'STRESS_NAMES visit={throne} count=1') for line in events],
                                 2, self.assets())
        partial = events[:next(i for i, line in enumerate(events) if line.startswith('STRESS visit=4 phase=left'))]
        self.assertEqual(stress.phase_markers(partial, 2, self.assets(), partial=True), result[:4])
        self.assertFalse(stress.needs_world_port(stress.STOPS[0], stress.STOPS[1]))
        self.assertTrue(stress.needs_world_port(stress.STOPS[7], stress.STOPS[8]))
        self.assertEqual({stop.weather for stop, _, _, _ in result}, {'clear', 'rain', 'snow', 'sand'})
        with self.assertRaisesRegex(ValueError, 'roster'):
            stress.phase_markers([line for line in events if not line.startswith('STRESS_CROWD visit=4 ')], 2, self.assets())
        with self.assertRaisesRegex(ValueError, 'ordered'):
            stress.phase_markers([line for line in events if not line.startswith('STRESS visit=4 phase=right ')], 2, self.assets())

    def test_recovery_gate_uses_late_matching_world_witnesses(self):
        stress = bench.stress_route
        stop = stress.STOPS[0]
        marks = {name: (second * 10**9, second * 1000) for name, second in
                 zip(stress.PHASES, (10, 11, 12, 16, 20))}
        timing = ('FRAME interval device=1 frame=90 focus=0 qpcHz=1000 samples=90 '
                  'lastQpc=20000 lastPresent=90 deltas=' + ','.join(['100'] * 90))
        eye = ','.join(map(str, fixture.spawn_for(stop.scene)[:3]))
        witness = (f'STRESS_RENDER tick=19500 eye={eye} yaw=0 gi=1 shadows=0 fog=1 '
                   'actors=1 point=0 materials=1 regional=0 clouds=0 water=0 ao=1')
        other_map = witness + ' map=NotKalimdor'
        local = witness + ' map=' + fixture.map_for(stop.scene)[2]
        markers = [(stop, marks, 'digest', stress.COUNT)]
        trace = f'STRESS_RENDER tick=19500 eye={eye} map={fixture.map_for(stop.scene)[2]} gi=1 shadows=1 actors=0'
        common, _ = stress.report([timing, trace], markers, foreground=False,
                                  require_recovery=True, common_witnesses=True)
        self.assertEqual(common['failures'], [])
        effects = common['checkpoints'][0]['gameplay_effects']
        self.assertEqual(set(effects), {'GI', 'shadows', 'actors'})
        self.assertEqual(effects['actors']['active_samples'], 0)
        failed, _ = stress.report([timing, trace.replace('gi=1', 'gi=0')], markers,
                                  foreground=False, require_recovery=True, common_witnesses=True)
        self.assertTrue(any('GI lacked' in issue for issue in failed['failures']))
        report, _ = stress.report([timing, other_map, local], markers, foreground=False)
        self.assertEqual(report['checkpoints'][0]['scene_samples'], 1)
        self.assertEqual(report['checkpoints'][0]['gameplay_tideglass'], {'world_samples': 1, 'water_samples': 0})
        self.assertEqual(report['checkpoints'][0]['gameplay_replay'], {})
        activity, _ = stress.report([
            timing, other_map, local.replace('19500', '10999'),
            local.replace('19500', '11000').replace('gi=1', 'gi=0'),
            local.replace('19500', '11250'), local, local.replace('19500', '20000'),
        ], markers, foreground=False)
        playing = activity['checkpoints'][0]['gameplay_effects']
        self.assertEqual(playing['GI'], dict(active_samples=2, samples=3, active_pct=66.67,
                                            first_after_ready_ms=250))
        self.assertEqual(playing['shadows'], dict(active_samples=0, samples=3, active_pct=0,
                                                 first_after_ready_ms=None))
        self.assertEqual(playing['AO']['first_after_ready_ms'], 0)
        self.assertNotIn('Forever fog', playing)
        before, _ = stress.report([timing, local.replace('19500', '10999')], markers, foreground=False)
        self.assertEqual(before['checkpoints'][0]['gameplay_effects'], {})
        def replay_report(values):
            rows = [local.replace('19500', str(19500 + i*100)) + suffix for i, suffix in enumerate(values)]
            data, _ = stress.report([timing, *rows], markers, foreground=False)
            return data['checkpoints'][0]['gameplay_replay']
        self.assertEqual(replay_report([' replayDrops=4 replayDenied=6', ' replayDrops=29 replayDenied=6']),
                         {'dropped_packets': 25, 'denied_growths': 0})
        def replay_gate(delta):
            active = local.replace('shadows=0', 'shadows=1')
            rows = [active + ' replayDrops=4 replayDenied=6',
                    active.replace('19500', '19700') + f' replayDrops={4 + delta} replayDenied=9']
            data, _ = stress.report([timing, *rows], markers, foreground=False, require_recovery=True)
            return data['failures']
        self.assertEqual(replay_gate(0), [])
        self.assertEqual(len(replay_gate(25)), 1)
        self.assertIn('dropped 25 shadow replay packets', replay_gate(25)[0])
        self.assertEqual(replay_report([' replayDrops=1']), {})
        self.assertEqual(replay_report([' replayDrops=1', '', ' replayDrops=2']), {})
        self.assertEqual(replay_report([' replayDrops=3', ' replayDrops=0', ' replayDrops=6']), {})
        with_water, _ = stress.report([
            timing, local + ' frame=8',
            'STRESS_WATER frame=8 current=1 shaded=0 finalDraw=1 halfCaps=0',
            local.replace('19500', '19700') + ' frame=16',
            'STRESS_WATER frame=16 current=0 shaded=0 finalDraw=0 halfCaps=1',
            local.replace('19500', '19800') + ' frame=24',
            'STRESS_WATER frame=32 current=1 shaded=1 finalDraw=1 halfCaps=0',
        ], markers, foreground=False)
        self.assertEqual(with_water['checkpoints'][0]['gameplay_tideglass'],
                         dict(world_samples=3, water_samples=2, current=1, shaded=0, finalDraw=1, halfCaps=1))
        observed, _ = stress.report([
            timing, local + ' frame=8 foreverFog=1 fogAtlas=1',
            'STRESS_WATER frame=8 current=1 shaded=0 finalDraw=1 halfCaps=0 drawStatus=1 underwater=1 reflection=1',
            'STRESS_LENS frame=8 rainLens=1 snowLens=0 frost=0 sandLens=0',
            'STRESS_LENS frame=9 rainLens=0 snowLens=1 frost=1 sandLens=0',
        ], markers, foreground=False)
        stop_report = observed['checkpoints'][0]
        self.assertEqual(stop_report['sampled_effects']['Forever fog']['state'], 'observed')
        self.assertEqual(stop_report['gameplay_effects']['Forever fog']['active_pct'], 100)
        self.assertEqual(stop_report['sampled_effects']['fog atlas']['state'], 'observed')
        self.assertNotIn('Forever fog', report['checkpoints'][0]['sampled_effects'])
        self.assertEqual(stop_report['gameplay_tideglass'],
                         dict(world_samples=1, water_samples=1, current=1, shaded=0, finalDraw=1,
                              halfCaps=0, drawStatus=1, underwater=1, reflection=1))
        self.assertEqual(stop_report['gameplay_weather_lens'],
                         dict(world_samples=1, lens_samples=1, rainLens=1, snowLens=0, frost=0, sandLens=0))
        failures = stress.water_diagnostics(['shader ps_underwater unavailable (0x8876086a)'] * 2 +
                                            ['owned world preparation failed request=1 error=6',
                                             'reflection producer=2 reason=CPU world preparation failed'])
        self.assertEqual(failures, dict(unavailable_shaders=['ps_underwater'], world_preparation_failures=1))
        logs = ['passes: 2 depth snapshots, 1 water composites, 0 slime composites, 0 underwater views',
                'passes: 9 depth snapshots, 4 water composites, 2 slime composites, 3 underwater views, 0 rings']
        self.assertEqual(stress.water_diagnostics(logs)['last_summary'],
                         dict(depth_snapshots=9, water_composites=4, slime_composites=2, underwater_views=3))
        self.assertEqual(len(report['recovery_issues']), 1)
        self.assertIn('shadows', report['recovery_issues'][0])
        self.assertEqual(report['failures'], [])
        required, _ = stress.report([timing, local], markers, foreground=False, require_recovery=True)
        self.assertEqual(required['failures'], report['recovery_issues'])
        unlit = local + ' shadowGeometry=1 shadowOwner=1 shadowLight=0'
        dark, _ = stress.report([timing, unlit], markers, foreground=False, require_recovery=True)
        self.assertTrue(dark['checkpoints'][0]['sampled_effects']['shadows']['unlit_at_departure'])
        self.assertEqual(dark['failures'], [])
        unloaded, _ = stress.report([timing, unlit.replace('shadowGeometry=1', 'shadowGeometry=0')], markers,
                                    foreground=False, require_recovery=True)
        self.assertEqual(unloaded['failures'], report['recovery_issues'])

        active = local.replace('shadows=0', 'shadows=1')
        gap = [active.replace('19500', '11000'), local.replace('19500', '12000'),
               local.replace('19500', '13001'), active]
        recovered, _ = stress.report([timing, *gap], markers, foreground=False, require_recovery=True)
        sampled = recovered['checkpoints'][0]['sampled_effects']['shadows']
        self.assertEqual(sampled['first_after_world_ms'], 0)
        self.assertEqual(sampled['longest_gameplay_absence_ms'], 1001)
        self.assertFalse(sampled['absent_at_end'])
        self.assertEqual(len(recovered['failures']), 1)
        self.assertIn('shadows absent for 1001 ms', recovered['failures'][0])
        allowed, _ = stress.report([timing, gap[0], gap[1], unlit.replace('19500', '13001'), active],
                                   markers, foreground=False, require_recovery=True)
        self.assertEqual(allowed['failures'], [])
        self.assertTrue(all({'GI', 'shadows'} <= set(stop.targets) for stop in stress.STOPS))

    def test_water_requires_draw_in_the_same_gameplay_frame(self):
        stress = bench.stress_route
        marks = {name: (second * 10**9, second * 1000) for name, second in
                 zip(stress.PHASES, (10, 11, 12, 16, 20))}
        timing = ('FRAME interval device=1 frame=90 focus=0 qpcHz=1000 samples=90 '
                  'lastQpc=20000 lastPresent=90 deltas=' + ','.join(['100'] * 90))
        for stop in (stress.STOPS[1], stress.STOPS[2]):
            eye = ','.join(map(str, fixture.spawn_for(stop.scene)[:3]))
            world = (f'STRESS_RENDER frame=8 tick=19500 eye={eye} map=Kalimdor gi=1 shadows=1 fog=1 '
                     'actors=1 point=0 materials=1 regional=0 clouds=0 water=1 ao=1')
            water = ('STRESS_WATER frame=8 current=1 shaded=0 finalDraw=1 halfCaps=1 '
                     'drawStatus=1 underwater=0 reflection=0')
            draw = 'underwater' if stop.scene == fixture.SUBMERGED else 'shaded'
            good = water.replace(draw + '=0', draw + '=1')
            def failures(row):
                return stress.report([timing, world, row], [(stop, marks, 'digest', stress.COUNT)],
                                     foreground=False, require_recovery=True, check_water=True)[0]['failures']
            self.assertEqual(failures(good), [])
            for bad in (water, good.replace('frame=8', 'frame=9'), good.replace('drawStatus=1', 'drawStatus=0')):
                self.assertIn('no confirmed ' + draw, failures(bad)[0])

    def test_one_slow_frame_and_gap_are_visible(self):
        stress = bench.stress_route
        tail = stress.frame_stats([40, 60] + [10] * 19998)
        self.assertEqual(tail['p99_9_ms'], 10)
        self.assertEqual(tail['p99_99_ms'], 10)
        self.assertEqual(tail['low_0_01_pct_fps'], 20)
        self.assertAlmostEqual(tail['low_0_1_pct_fps'], 20000 / 280)
        self.assertEqual(stress.frame_stats([40])['low_0_01_pct_fps'], 25)
        line = ('FRAME interval device=1 frame=4 focus=0 qpcHz=10000000 samples=4 '
                'lastQpc=1800000 lastPresent=4 deltas=100000,100000,1500000,100000')
        rows = stress.present_rows([line], 0, 180_000_000, False)
        self.assertEqual(len(rows), 4)
        self.assertEqual(stress.frame_stats([stress.milliseconds(at-before) for at,before,_,_ in rows])['over_100_ms'], 1)
        self.assertEqual(stress.active_intervals([(1, {'gi': '0'}), (4_000_001, {'gi': '1'}),
                                                 (8_000_001, {'gi': '0'}), (12_000_001, {'gi': '1'})], 'gi')
                         ['longest_sampled_loss_ms'], 4)
        with self.assertRaisesRegex(ValueError, 'Overlapping'):
            stress.present_rows([line,line], 0, 180_000_000, False)
        unfocused = line.replace('focus=0', 'focus=1')
        with self.assertRaisesRegex(ValueError, 'focus changed'):
            stress.present_rows([line, unfocused], 0, 180_000_000, False)
        self.assertEqual(stress.present_rows([line, unfocused], 0, 180_000_000, False, partial=True), rows)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows benchmark main() required')
    def test_extended_default_window_keeps_replay_restrictions(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            client, runtime, backend = root / 'client', root / 'runtime', root / 'd3d9.dll'
            client.mkdir()
            runtime.mkdir()
            backend.write_bytes(b'dxvk')
            base = ['benchmark_gameplay.py', '--client', str(client), '--runtime', str(runtime),
                    '--output', str(root / 'result'), '--case', 'x86-dxvk', '--backend', str(backend),
                    '--desktop', 'private', '--effects', '1', '--engine-mode', 'accelerated',
                    '--replay-seconds', '60', '--scene', 'crowd8', 'ratchet']
            with (patch.object(sys, 'argv', base),
                  patch.object(bench.live.fp, 'is_client', return_value=True),
                  patch.object(bench, 'primary_display_pixels', return_value=(3840, 2160)),
                  patch.object(bench.live, 'data_locale', return_value='enGB'),
                  patch.object(bench, 'run_scenes', return_value=[{'status': 'PASS'}]) as run):
                self.assertEqual(bench.main(), 0)
                args = run.call_args.args[0]
                self.assertEqual(args.scene, ['crowd8', 'ratchet'])
                self.assertEqual(args.replay_seconds, 60)
                self.assertTrue(args.present_intervals)
                self.assertIsNone(args.replay_work)
            for extra, message in ((['--replay-work', 'direct'], 'M2 comparisons require'),
                                   (['--render-profile'], 'An extended window requires'),
                                   (['--effects', '0'], 'Extended windows require')):
                with (self.subTest(extra=extra), patch.object(sys, 'argv', [*base, *extra]),
                      patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                    with self.assertRaises(SystemExit) as failure:
                        bench.main()
                    self.assertEqual(failure.exception.code, 2)
                    self.assertIn(message, stderr.getvalue())

    @unittest.skipUnless(sys.platform == 'win32', 'Windows benchmark main() required')
    def test_explore_opens_one_visible_scene_and_rejects_measurement_options(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            client, runtime_dir = root / 'client', root / 'runtime'
            (client / 'VulkanShaders').mkdir(parents=True)
            (client / 'VulkanShaders/manifest.txt').write_text('manifest\n', encoding='ascii')
            (client / 'WowClient64.exe').write_bytes(b'exe')
            runtime_dir.mkdir()

            def run(name, *options, status='EXPLORED'):
                argv = ['benchmark_gameplay.py', '--client', str(client), '--runtime', str(runtime_dir),
                        '--output', str(root / name), '--case', 'x64-vklayer', '--resolution', '1280x720', *options]
                with (patch.object(sys, 'argv', argv), patch.object(sys, 'stderr', new_callable=StringIO) as stderr,
                      patch.object(bench, 'primary_display_pixels', return_value=(1920, 1080)),
                      patch.object(bench.live, 'data_locale', return_value='enUS'),
                      patch.object(bench, 'run_scenes', return_value=[{'status': status}]) as scenes):
                    try:
                        code = bench.main()
                    except SystemExit as error:
                        return error.code, None, stderr.getvalue()
                return code, scenes.call_args.args[0], ''

            code, args, _ = run('explore', '--explore', '--scene', 'crowd8', '--weather', 'snow', '--world-minute', '1200',
                                '--effects', '1')
            self.assertEqual((code, args.desktop, args.capture_frame), (0, 'foreground', False))
            self.assertEqual(json.loads((root / 'explore/summary.json').read_text())['status'], 'EXPLORED')
            self.assertEqual(run('failed', '--explore', '--scene', 'crowd8', status='FAIL')[0], 1)
            self.assertEqual(run('timed', '--scene', 'crowd8', status='PASS')[1].desktop, 'private')

            for index, (options, message) in enumerate((
                    ((), 'exactly one scene'),
                    (('--scene', 'crowd8', 'ratchet'), 'exactly one scene'),
                    (('--scene', 'stress-route'), 'exactly one scene'),
                    (('--scene', 'crowd8', '--desktop', 'private'), 'visible foreground window'),
                    (('--scene', 'crowd8', '--render-profile'), '--render-profile'),
                    (('--scene', 'crowd8', '--capture-frame'), '--capture-frame'),
                    (('--scene', 'crowd8', '--spell-visual-kit', '3770'), '--spell-visual-kit'))):
                with self.subTest(options=options):
                    code, _, error = run(f'rejected-{index}', '--explore', *options)
                    self.assertEqual(code, 2)
                    self.assertIn(message, error)

            code, args, error = run('ray-query', '--explore', '--scene', 'crowd8', '--effects', '1', '--gi-ray-query', 'on')
            self.assertEqual((code, error), (0, ''))
            self.assertEqual((args.gi_ray_query, args.walk_route), ('on', None))

            walk = ('--walk-route', str(WALK_ROUTE), '--effects', '1', '--gi-ray-query', 'on')
            code, args, error = run('walk', '--explore', '--scene', 'ratchet', *walk)
            self.assertEqual((code, error), (0, ''))
            self.assertEqual(args.spawn, tuple(json.loads(WALK_ROUTE.read_text())['spawn']))
            self.assertEqual(args.spawn_map, fixture.parse_spawn_map('Kalimdor'))
            self.assertEqual(args.walk_route['sha256'], bench.live.digest(WALK_ROUTE))
            broken = root / 'broken.json'
            broken.write_text('{}', encoding='ascii')
            for index, (options, message) in enumerate((
                    (('--scene', 'ratchet', *walk), 'requires --explore'),
                    (('--explore', '--scene', 'ratchet', *walk, '--case', 'stock-vulkan'), 'x64-vklayer case'),
                    (('--explore', '--scene', 'crowd8', *walk), 'needs --scene ratchet'),
                    (('--explore', '--scene', 'ratchet', 'crowd8', *walk), 'needs --scene ratchet'),
                    (('--explore', '--scene', 'ratchet', *walk, '--spawn=1,2,3,4'), 'Remove --spawn'),
                    (('--explore', '--scene', 'ratchet', *walk, '--spawn-map', '1'), 'Remove --spawn'),
                    (('--explore', '--scene', 'ratchet', '--walk-route', str(broken)), 'exactly the fields'),
                    (('--explore', '--scene', 'ratchet', '--walk-route', str(root / 'none.json')), 'none.json'))):
                with self.subTest(options=options):
                    code, _, error = run(f'walk-rejected-{index}', *options)
                    self.assertEqual(code, 2)
                    self.assertIn(message, error)

    def test_explore_logs_in_once_then_waits_for_the_player_to_close_the_game(self):
        with TemporaryDirectory() as tmp:
            log = Path(tmp) / 'server.log'
            log.write_text('CHAR_LIST\n', encoding='ascii')
            process, server = Mock(pid=7), Mock()
            server.poll.return_value = None
            polls = iter([None, None, None, None, 0])
            process.poll.side_effect = lambda: next(polls, 0)

            def advance(*_, **__):
                if login.call_count == 2:
                    log.write_text('CHAR_LIST\nPLAYER_SPAWN map=1\n', encoding='ascii')

            with (patch.object(bench.live, 'process_windows', return_value=[11]),
                  patch.object(bench.live, 'focus_private_window', return_value=True) as focus,
                  patch.object(bench.live, 'advance_login', side_effect=advance) as login,
                  patch.object(bench.time, 'sleep'), patch.object(sys, 'stdout', new_callable=StringIO)):
                bench.explore_client(process, server, log, 'GxWindowClass', 180)
                self.assertEqual((focus.call_count, login.call_count), (1, 2))

                process.poll.side_effect = None
                process.poll.return_value = 1
                log.write_text('CHAR_LIST\n', encoding='ascii')
                with self.assertRaisesRegex(ValueError, 'closed before'):
                    bench.explore_client(process, server, log, 'GxWindowClass', 180)
                process.poll.return_value = None
                with self.assertRaisesRegex(ValueError, 'did not enter the world within 0s'):
                    bench.explore_client(process, server, log, 'GxWindowClass', 0)
                server.poll.return_value = 1
                with self.assertRaisesRegex(ValueError, 'loopback fixture stopped'):
                    bench.explore_client(process, server, log, 'GxWindowClass', 180)

    def test_walk_route_covers_two_minutes_and_bad_routes_are_refused(self):
        route = bench.load_walk_route(WALK_ROUTE)
        self.assertEqual(route['events'][-1]['seconds'], 120)
        good = json.loads(WALK_ROUTE.read_text())
        press, *_, release = good['events']
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / 'route.json'
            for change, message in (
                    ({'scene': 'harbour'}, 'walking scene'), ({'scene': 'nowhere'}, 'walking scene'),
                    ({'scene': 'stress-route'}, 'walking scene'), ({'scene': ['ratchet']}, 'walking scene'),
                    ({'map': 'Draenor'}, 'expected 0/Azeroth'), ({'spawn': [1, 2, 3]}, 'expected 4 numbers'),
                    ({'warmup_seconds': -1}, 'not a time'), ({'warmup_seconds': True}, 'not a time'),
                    ({'extra': 1}, 'exactly the fields'), ({'events': []}, 'press and release'),
                    ({'events': [press]}, 'press and release'), ({'events': [release]}, 'unexpected forward up'),
                    ({'events': [press, press, release]}, 'unexpected forward down'),
                    ({'events': [{**press, 'key': 'jump'}, release]}, 'unexpected jump'),
                    ({'events': [{**press, 'seconds': 130}, release]}, 'time order'),
                    ({'checkpoints': [120]}, 'inside the walk'), ({'checkpoints': [60, 30]}, 'time order'),
                    ({'checkpoints': []}, 'time order')):
                with self.subTest(change=change):
                    path.write_text(json.dumps({**good, **change}), encoding='ascii')
                    with self.assertRaisesRegex(ValueError, message):
                        bench.load_walk_route(path)

    def walk(self, *, focus=lambda now: 11, exits=lambda now: None, server_exits=lambda now: None):
        """Play the shipped route on a fake clock. Returns the walk record, the posted keys and the error."""
        clock = [5_000_000_000]
        posted, walk = [], {}

        def now():
            return (clock[0] - 5_000_000_000) / 1e9

        def sleep(seconds):
            clock[0] += max(int(seconds * 1e9), 1000)

        process, server = Mock(pid=7), Mock()
        process.poll.side_effect = lambda: exits(now())
        server.poll.side_effect = lambda: server_exits(now())
        with (patch.object(bench.fixture, 'benchmark_clock_ns', side_effect=lambda: clock[0]),
              patch.object(bench.time, 'sleep', side_effect=sleep),
              patch.object(bench, 'foreground_window', side_effect=lambda: focus(now())),
              patch.object(bench, 'post_walk_key', side_effect=lambda *key: posted.append((round(now(), 3), *key)))):
            try:
                bench.walk_client(process, server, 11, bench.load_walk_route(WALK_ROUTE), walk)
            except ValueError as error:
                return walk, posted, str(error)
        return walk, posted, None

    def test_walk_sends_timed_keys_to_its_own_window(self):
        walk, posted, error = self.walk()
        self.assertIsNone(error)
        self.assertEqual(walk['status'], 'COMPLETE')
        self.assertEqual(posted, [(45, 11, 'forward', 'down'), (145, 11, 'turn-left', 'down'),
                                  (145.2, 11, 'turn-left', 'up'), (165, 11, 'forward', 'up')])
        self.assertEqual([(event['seconds'], round(event['actual_seconds'], 3)) for event in walk['events']],
                         [(0, 0), (100, 100), (100.2, 100.2), (120, 120)])
        self.assertEqual(walk['start']['tick_ns'], 50_000_000_000)
        self.assertRegex(walk['start']['log_time'], r'^\d\d:\d\d:\d\d\.\d{3}$')
        self.assertAlmostEqual((walk['end']['tick_ns'] - walk['start']['tick_ns']) / 1e9, 120, places=3)

    def test_walk_stops_and_releases_keys_when_the_window_loses_focus(self):
        walk, posted, error = self.walk(focus=lambda now: 11 if now < 75 else 12)
        self.assertIn('lost focus', error)
        self.assertEqual((walk['status'], len(walk['events'])), ('INTERRUPTED', 1))
        self.assertNotIn('end', walk)
        self.assertEqual([key[1:] for key in posted], [(11, 'forward', 'down'), (11, 'forward', 'up')])
        self.assertLess(posted[-1][0], 75.1)
        for options, message in (({'focus': lambda now: None}, 'lost focus'), ({'exits': lambda now: 0}, 'client closed'),
                                 ({'server_exits': lambda now: 1 if now > 10 else None}, 'fixture stopped')):
            with self.subTest(message=message):
                walk, posted, error = self.walk(**options)
                self.assertIn(message, error)
                self.assertEqual((walk['status'], posted), ('INTERRUPTED', []))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows key messages required')
    def test_walk_keys_are_posted_to_one_window(self):
        with patch.object(bench.ctypes, 'windll') as windll:
            windll.user32.MapVirtualKeyW.return_value = 0x11
            bench.post_walk_key(11, 'forward', 'down')
            bench.post_walk_key(11, 'forward', 'up')
            self.assertEqual([call.args for call in windll.user32.PostMessageW.call_args_list],
                             [(11, 0x100, 0x57, 0x110001), (11, 0x101, 0x57, 0xc0110001)])
            windll.user32.PostMessageW.return_value = 0
            with self.assertRaisesRegex(ValueError, 'did not accept'):
                bench.post_walk_key(11, 'forward', 'down')

    def test_explore_starts_the_walk_after_the_spawn(self):
        with TemporaryDirectory() as tmp:
            log = Path(tmp) / 'server.log'
            log.write_text('CHAR_LIST\nPLAYER_SPAWN map=1\n', encoding='ascii')
            process, server, walk = Mock(pid=7), Mock(), {}
            process.poll.return_value = server.poll.return_value = None
            route = bench.load_walk_route(WALK_ROUTE)
            with (patch.object(bench.live, 'process_windows', return_value=[11]), patch.object(bench, 'walk_client') as play,
                  patch.object(sys, 'stdout', new_callable=StringIO)):
                bench.explore_client(process, server, log, 'GxWindowClass', 180, route=route, walk=walk)
            play.assert_called_once_with(process, server, 11, route, walk)

    def walk_attempt(self, root, *, walk=None, stop_at=None, device=True, moves=True):
        """Run one attempt with a fake client and server. Returns the report, manifest, server command and client environment."""
        second = 1_000_000_000
        root.mkdir()
        graphics = root / 'graphics.wtf'
        graphics.write_text('SET extShadowQuality "5"\n', encoding='ascii')
        (root / 'manifest.txt').write_text('manifest\n', encoding='ascii')
        route = bench.load_walk_route(WALK_ROUTE)
        args = Namespace(case='x64-vklayer', output=root / 'run', resolution='1280x720', msaa=1, locale='enUS', desktop='foreground',
                         render_profile=False, effects=1, evidence_family='1', keep_client=True, d3d11_direct_composite=None,
                         dxvk_adapter=None, validation=False, vulkan_shaders=root, graphics=graphics, client=root, maximize=False,
                         explore=True, gi_ray_query='on', walk_route=route, spawn=route['spawn'],
                         spawn_map=fixture.parse_spawn_map(route['map']), timeout=180)
        launched = []

        def stage(_, scene, client, report):
            (client / 'northlight').mkdir(parents=True)
            report.update(runtime_sha256={'northlight/northlight.vulkan.dll': 'b' * 64}, client_sha256={'installed': 'c' * 64},
                          settings={'quality': {'GI': '1'}})
            (client / 'northlight/northlight.vulkan.log').write_text(
                '12:00:00.000 [    1] DEVICE 1a gpu="Test GPU" vendor=10de device=2206 driver=94c50000 api=1.3.1\n' if device
                else 'nothing\n', encoding='ascii')

        def launch(command, **options):
            launched.append((command, options.get('env')))
            if '--auth-port' in command:
                lines = ['READY auth=1 world=2', 'PLAYER_SPAWN map=1 position=(-1176.0, -3448.0, 93.5, 1.1868)']
                if moves:
                    lines += [f'PLAYER_MOVE tick_ns={100 * second + tick * second // 2} map=1 position={tick * 3.5:.3f},0.000,93.000 '
                              f'facing=1.2000 flags={int(tick < 240):08x} opcode=0ee' for tick in range(241)]
                options['stdout'].write(('\n'.join(lines) + '\n').encode())
                options['stdout'].flush()
            return Mock(pid=7, poll=Mock(return_value=None))

        def play(process, server, hwnd, route, record):
            record.update(walk or {'status': 'COMPLETE', 'start': {'log_time': '12:00:00.000', 'tick_ns': 100 * second},
                                   'events': [], 'end': {'log_time': '12:02:00.000', 'tick_ns': 220 * second}})
            if stop_at:
                raise ValueError(stop_at)

        with (patch.object(bench, 'stage', side_effect=stage), patch.object(bench, 'write_runtime'),
              patch.object(bench, 'verify_launched_client'), patch.object(bench, 'walk_client', side_effect=play),
              patch.object(bench, 'stop_server'), patch.object(bench.live, 'close_client') as close,
              patch.object(bench.live, 'process_windows', return_value=[11]),
              patch.object(bench.live, 'graphics_profile', return_value='SET gxApi "d3d9"\n'),
              patch.object(bench.live, 'runtime_client_config', return_value=b''),
              patch.object(bench.live, 'realmlist_path', return_value='realmlist.wtf'),
              patch.object(bench.live, 'realmlist_config', return_value=''),
              patch.object(bench.subprocess, 'Popen', side_effect=launch), patch.object(sys, 'stdout', new_callable=StringIO)):
            report = bench.attempt(args, 'ratchet')
        close.assert_called_once()
        manifest = json.loads((root / 'run/x64-vklayer/ratchet/walk-manifest.json').read_text())
        return report, manifest, launched[0][0], launched[1][1]

    @unittest.skipUnless(sys.platform == 'win32', 'Windows process flags required')
    def test_walk_passes_the_route_and_saves_a_manifest_beside_the_logs(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            report, manifest, command, environment = self.walk_attempt(root / 'good')
            self.assertEqual(report['status'], 'EXPLORED', report.get('error'))
            self.assertIn('--spawn=-1176.0,-3448.0,93.5,1.1868', command)
            self.assertEqual(command[command.index('--spawn-map') + 1], '1')
            self.assertNotIn('--flying', command)
            self.assertEqual(environment['NORTHLIGHT_VKLAYER_GI_RAY_QUERY'], '1')
            self.assertTrue((root / 'good/run/x64-vklayer/ratchet/northlight.vulkan.log').is_file())
            self.assertEqual(manifest['status'], 'COMPLETE')
            self.assertEqual((manifest['build_id'], manifest['driver'], manifest['hardware']['gpu'], manifest['resolution']),
                             ('b' * 64, '94c50000', 'Test GPU', '1280x720'))
            self.assertEqual(manifest['route_sha256'], bench.live.digest(WALK_ROUTE))
            self.assertEqual(manifest['settings'], {'quality': {'GI': '1'}})
            self.assertEqual([(row['checkpoint'], row['position'][0]) for row in manifest['positions']],
                             [('start', 0), ('30', 210), ('60', 420), ('90', 630), ('110', 770), ('end', 840)])

            stopped = {'status': 'INTERRUPTED', 'reason': 'the game window lost focus', 'events': [],
                       'start': {'log_time': '12:00:00.000', 'tick_ns': 100_000_000_000}}
            report, manifest, *_ = self.walk_attempt(root / 'stopped', walk=stopped, stop_at='The walk was interrupted: focus')
            self.assertEqual((report['status'], manifest['status'], manifest['reason']),
                             ('FAIL', 'INTERRUPTED', 'the game window lost focus'))
            self.assertEqual(report['error'], 'The walk was interrupted: focus')
            for name, options, missing in (('still', {'moves': False}, 'player movement'), ('unknown', {'device': False}, 'driver')):
                with self.subTest(name=name):
                    report, manifest, *_ = self.walk_attempt(root / name, **options)
                    self.assertEqual((report['status'], manifest['status']), ('FAIL', 'FAILED'))
                    self.assertIn(missing, manifest['reason'])

    @unittest.skipUnless(sys.platform == 'win32', 'Windows process flags required')
    def test_walk_client_starts_with_the_movement_keys_bound(self):
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary) / 'walk'
            self.walk_attempt(root)
            bindings = {path.parent.relative_to(path.parents[2]).as_posix(): path.read_bytes()
                        for path in root.rglob('bindings-cache.wtf')}
            self.assertEqual(bindings, {'Account/NORTHLIGHT': b'BINDINGMODE 0\r\nbind W MOVEFORWARD\r\nbind A TURNLEFT\r\n'
                                                              b'bind D TURNRIGHT\r\n'})

    def test_walk_position_reads_between_moves_and_refuses_gaps(self):
        moves = bench.walk_moves([
            'PLAYER_SPAWN map=1 position=(1.0, 2.0, 3.0, 0.5)',
            'PLAYER_MOVE tick_ns=1000000000 map=1 position=0.000,0.000,0.000 facing=0.5000 flags=00000001 opcode=0b5',
            'PLAYER_MOVE_MALFORMED tick_ns=1200000000 opcode=0ee size=3',
            'PLAYER_MOVE tick_ns=1500000000 map=1 position=4.000,0.000,0.000 facing=0.5000 flags=00000001 opcode=0ee',
            'PLAYER_MOVE tick_ns=4000000000 map=1 position=9.000,0.000,0.000 facing=0.7000 flags=00000000 opcode=0b7'])
        self.assertEqual(bench.walk_position(moves, 500_000_000), {'position': [1, 2, 3], 'facing': .5})
        self.assertEqual(bench.walk_position(moves, 1_250_000_000), {'position': [2, 0, 0], 'facing': .5})
        self.assertIsNone(bench.walk_position(moves, 2_000_000_000))
        self.assertEqual(bench.walk_position(moves, 9_000_000_000), {'position': [9, 0, 0], 'facing': .7})
        self.assertIsNone(bench.walk_position(moves[:-1], 1_600_000_000))
        self.assertIsNone(bench.walk_position([], 0))

    def test_explore_server_keeps_the_scene_characters(self):
        self.assertEqual(bench.server_mode(Namespace(explore=True)), ['--photo-mode', '--photo-crowd'])
        self.assertEqual(bench.server_mode(Namespace()), ['--gameplay-benchmark'])

    @unittest.skipUnless(sys.platform == 'win32', 'Windows benchmark main() required')
    def test_menu_backdrop_and_weather_flags_and_screenshot_isolation(self):
        from PIL import Image

        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            client, data, runtime_dir, shaders, backend = (root / name for name in ('client', 'data', 'runtime', 'shaders', 'd3d9.dll'))
            for d in (client, data, runtime_dir, shaders):
                d.mkdir()
            backend.write_bytes(b'dxvk')
            (client / 'WowClient64.exe').write_bytes(b'exe')
            (shaders / 'manifest.txt').write_text('manifest\n', encoding='ascii')
            base = ['benchmark_gameplay.py', '--client', str(client), '--data', str(data), '--runtime', str(runtime_dir),
                    '--scene', 'ratchet']
            for idx, (case, flag) in enumerate((('x64-d3d11', '--menu-backdrop'), ('x64-vklayer', '--menu-backdrop'),
                                                ('x64-dxvk', '--menu-backdrop'), ('x64-d3d11', '--menu-weather'),
                                                ('x64-vklayer', '--menu-weather'))):
                argv = [*base, '--output', str(root / f'out-{idx}'), '--case', case, '--resolution', '1280x720']
                if case == 'x64-vklayer':
                    argv += ['--vulkan-shaders', str(shaders)]
                if case == 'x64-dxvk':
                    argv += ['--backend', str(backend)]
                argv += [flag, 'orc'] if flag == '--menu-backdrop' else [flag]
                with (patch.object(sys, 'argv', argv),
                      patch.object(bench.live.fp, 'is_client', return_value=True),
                      patch.object(bench, 'primary_display_pixels', return_value=(1920, 1080)),
                      patch.object(bench.live, 'data_locale', return_value='enUS'),
                      patch.object(bench, 'run_scenes', return_value=[{'status': 'PASS'}]) as mocked_run):
                    self.assertEqual(bench.main(), 0)
                    self.assertTrue(mocked_run.called, (case, flag))
            for idx, (case, extra_flags, expected) in enumerate((
                    ('x64-dxvk', ['--backend', str(backend), '--menu-weather'], '--menu-weather requires'),
                    ('x86-dxvk', ['--backend', str(backend), '--menu-backdrop', 'dwarf'], '--menu-backdrop requires'))):
                with (patch.object(sys, 'argv', [*base, '--output', str(root / f'err-{idx}'), '--case', case, *extra_flags]),
                      patch.object(sys, 'stderr', new_callable=StringIO) as stderr):
                    with self.assertRaises(SystemExit) as error:
                        bench.main()
                    self.assertEqual(error.exception.code, 2)
                    self.assertIn(expected, stderr.getvalue())

            shots = root / 'Screenshots'
            shots.mkdir()
            def write_gradient(path, bias):
                img = Image.new('RGB', (32, 32))
                for y in range(32):
                    for x in range(32):
                        img.putpixel((x, y), ((x * 7 + bias) & 255, (y * 7 + bias) & 255, ((x + y) * 3 + bias) & 255))
                img.save(path)
            menu_tga = shots / 'WoWScrnShot_010126_000001.tga'
            write_gradient(menu_tga, 0)
            moved = bench.move_menu_screenshot(shots, root / 'menu-screenshots', root / 'menu.png', '32x32', 0)
            self.assertEqual(moved['width'], 32)
            self.assertEqual(list(shots.glob('WoWScrnShot_*.tga')), [])
            world_tga = shots / 'WoWScrnShot_010126_000002.tga'
            write_gradient(world_tga, 30)
            world_shot = bench.game_screenshot(shots, root / 'world.png', '32x32', 0)
            self.assertEqual(world_shot['width'], 32)

    def test_vklayer_stages_sky_assets_and_records_celestial_profiles_hash(self):
        self.assertEqual(bench.evidence_family('Sky'), 'Sky')
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            client_src = root / 'client-src'
            runtime_dir = root / 'runtime'
            data_dir = root / 'data'
            data_dir.mkdir()
            (client_src / 'WowClient64.exe').parent.mkdir(parents=True, exist_ok=True)
            (client_src / 'WowClient64.exe').write_bytes(b'MZ' + b'\x00' * 64)
            (client_src / 'world-cache' / 'celestial').mkdir(parents=True)
            for name in ('sun.fct', 'sun.fcm', 'moon.fct', 'moon.fcm'):
                (client_src / 'world-cache' / 'celestial' / name).write_bytes(f'client-{name}'.encode())
            (client_src / 'appearance-presets').mkdir(parents=True)
            (client_src / 'appearance-presets' / 'Vibrant.ini').write_text('[default]\n', encoding='ascii')
            (client_src / 'celestial-profiles.ini').write_text('[default]\nsun_disc=1 1 1\n', encoding='ascii')
            (client_src / 'northlight-emission.bin').write_bytes(b'emit')
            (client_src / 'forever-atmosphere.bin').write_bytes(b'forever')
            (client_src / 'northlight').mkdir(parents=True)
            (client_src / 'northlight' / 'aurora-mask.blp').write_bytes(b'aurora')

            for rel in bench.VKLAYER_FILES:
                p = runtime_dir / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text('debug = 0\n', encoding='ascii') if p.suffix == '.ini' else p.write_bytes(b'vklayer')
            (runtime_dir / 'northlight-quality.ini').write_text('[Quality]\nEffects=1\n', encoding='ascii')
            (runtime_dir / 'celestial-profiles.ini').write_text('[default]\nsun_disc=0.9 0.8 0.7\n', encoding='ascii')
            (runtime_dir / 'appearance-presets').mkdir(parents=True)
            (runtime_dir / 'appearance-presets' / 'Classic.ini').write_text('[default]\n', encoding='ascii')

            for scene in ('ratchet', 'valgarde', 'aurora'):
                staged = root / f'staged-{scene}'
                report = {'runtime': {}}
                args = Namespace(case='x64-vklayer', client=client_src, runtime=runtime_dir, data=data_dir,
                                 effects=1, evidence_family='Sky', render_profile=False, locale='enGB')
                with (patch.object(bench.live, 'copies', return_value=[Path('WowClient64.exe')]),
                      patch.object(bench.live, 'stage_pe'),
                      patch.object(bench.live, 'link_asset', side_effect=bench.shutil.copyfile)):
                    bench.stage(args, scene, staged, report)
                self.assertIn('celestial-profiles.ini', report['runtime_sha256'])
                self.assertEqual((staged / 'celestial-profiles.ini').read_text(encoding='ascii'),
                                 '[default]\nsun_disc=0.9 0.8 0.7\n')
                for rel in ('appearance-presets/Vibrant.ini', 'appearance-presets/Classic.ini',
                            'world-cache/celestial/sun.fct', 'world-cache/celestial/sun.fcm',
                            'world-cache/celestial/moon.fct', 'world-cache/celestial/moon.fcm',
                            'northlight-emission.bin', 'forever-atmosphere.bin', 'northlight/aurora-mask.blp'):
                    self.assertTrue((staged / rel).is_file(), (scene, rel))

            # Effects=0 rejects any newly added Sky log line.
            ev_root = root / 'ev'
            ev_root.mkdir()
            shaders = root / 'shaders'
            shaders.mkdir()
            (ev_root / 'vulkan.log').write_text(
                'swapchain created 1280x720, B8G8R8A8_UNORM / SRGB_NONLINEAR, IMMEDIATE\nfirst frame presented\n')
            base_log = (
                'LAYER VK_LAYER_NORTHLIGHT loaded into WowClient64.exe (interface 2)\n'
                f'MANIFEST {shaders} records=2 spirvFilesHashed=2\n'
                'GATE evidence=Sky\n'
                'CONTACTAO settings: debug=0 bloom=0 worldfog=0 regionalfog=0 hide=none strength=0.000 '
                'haze=0 nightbrightness=0 rainlens=0 snowlens=0 snowfrost=0 sandlens=0\n'
                'OUTDOOR settings: fogclouds=0\nSKYCLOUDS settings: skyclouds=0\n'
                'TIDEGLASS settings: tideglassunderwater=0\n'
                'VULKAN world effects disabled\nSHOT wrote 1280x720 world target\n')
            ev_args = Namespace(case='x64-vklayer', resolution='1280x720', vulkan_shaders=shaders, effects=0)
            (ev_root / 'northlight.vulkan.log').write_text(base_log, encoding='utf-8')
            bench.backend_evidence(ev_args, ev_root)
            for forbidden in ('SKYDOME forever active map=Kalimdor\n', 'SKYLAYERS clock artwork replaced index=0\n',
                              'SKYFLASH active frame=2 rgb=0.1,0.1,0.1\n', 'AURORAGI snapshot active map=Northrend peak=1.0\n',
                              'REGIONALAPPEARANCE active map=Kalimdor zone=0 frame=1 weights=1/0/0\n'):
                (ev_root / 'northlight.vulkan.log').write_text(base_log + forbidden, encoding='utf-8')
                with self.subTest(forbidden=forbidden), self.assertRaisesRegex(ValueError, 'Effects=0'):
                    bench.backend_evidence(ev_args, ev_root)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows benchmark main() required')
    def test_custom_spawn_main_accepts_coordinates_and_map(self):
        custom = (-9470.717, 34.201702, 56.96626, 5.1194916)
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            client_src = root / 'client-src'
            data_dir = client_src / 'Data' / 'enUS'
            data_dir.mkdir(parents=True)
            (client_src / 'Wow.exe').write_bytes(b'MZ' + b'\x00' * 64)
            (data_dir / 'locale-enUS.MPQ').write_bytes(b'mpq')

            for idx, spawn_argv in enumerate((
                    ['--spawn', '-9470.717', '34.201702', '56.96626', '5.1194916'],
                    ['--spawn=-9470.717,34.201702,56.96626,5.1194916'])):
                out_dir = root / f'out-{idx}'
                argv = ['benchmark_gameplay.py', '--case', 'stock-x86', '--scene', 'stormwind',
                        '--client', str(client_src), '--output', str(out_dir), *spawn_argv]
                captured = {}

                def fake_run(args):
                    captured['spawn'] = args.spawn
                    return [{'status': 'PASS'}]

                with (self.subTest(spawn_argv=spawn_argv),
                      patch.object(sys, 'argv', argv),
                      patch.object(bench.live.fp, 'is_client', return_value=True),
                      patch.object(bench, 'primary_display_pixels', return_value=(3840, 2160)),
                      patch.object(bench, 'run_scenes', side_effect=fake_run)):
                    self.assertEqual(bench.main(), 0)
                self.assertEqual(captured['spawn'], custom)

            # Explore mode accepts --spawn and --spawn-map.
            explore_out = root / 'out-explore'
            explore_argv = ['benchmark_gameplay.py', '--case', 'stock-x86', '--scene', 'stormwind',
                            '--explore', '--client', str(client_src), '--output', str(explore_out),
                            '--spawn=-9470.717,34.201702,56.96626,5.1194916', '--spawn-map', 'Outland']
            with (patch.object(sys, 'argv', explore_argv),
                  patch.object(bench.live.fp, 'is_client', return_value=True),
                  patch.object(bench, 'primary_display_pixels', return_value=(3840, 2160)),
                  patch.object(bench, 'run_scenes', return_value=[{'status': 'EXPLORED'}]) as run_scenes):
                self.assertEqual(bench.main(), 0)
            self.assertEqual(run_scenes.call_args.args[0].spawn, custom)
            self.assertEqual(run_scenes.call_args.args[0].spawn_map, (530, 3483, 'Expansion01'))

    def test_custom_spawn_validation_staging_and_server_passthrough(self):
        custom = (-9470.717, 34.201702, 56.96626, 5.1194916)
        with TemporaryDirectory(dir=bench.live.fp.output_dir()) as temporary:
            root = Path(temporary)
            client_src = root / 'client-src'
            data_dir = client_src / 'Data' / 'enUS'
            data_dir.mkdir(parents=True)
            (client_src / 'Wow.exe').write_bytes(b'MZ' + b'\x00' * 64)
            (data_dir / 'locale-enUS.MPQ').write_bytes(b'mpq')

            # Reject invalid spawn inputs and incompatible flags.
            for bad_args in (
                    ['--scene', 'stormwind', '--spawn', '1', '2', '3'],
                    ['--scene', 'stormwind', '--spawn', '1', '2', 'nan', '0'],
                    ['--scene', 'stormwind', 'crowd8', '--spawn', '1', '2', '3', '0'],
                    ['--scene', 'stress-route', '--spawn', '1', '2', '3', '0'],
                    ['--scene', 'stormwind', '--spawn-map', 'Outland'],
                    ['--scene', 'stormwind', '--spawn', '1', '2', '3', '0', '--spawn-map', 'Pandaria']):
                argv = ['benchmark_gameplay.py', '--case', 'stock-x86', '--client', str(client_src),
                        '--output', str(root / 'bad'), *bad_args]
                with (self.subTest(bad_args=bad_args),
                      patch.object(sys, 'argv', argv),
                      patch.object(sys, 'stderr', new_callable=StringIO),
                      self.assertRaises(SystemExit) as exited):
                    bench.main()
                self.assertEqual(exited.exception.code, 2)

            # stage() selects the 7x7 tile window around the custom spawn instead of the scene anchor.
            seen_tiles = {}

            def fake_copies(src, world, game, tiles=None, **kwargs):
                seen_tiles['world'] = world
                seen_tiles['tiles'] = tiles
                return [Path('Wow.exe')]

            stage_args = Namespace(case='stock-x86', client=client_src, data=client_src / 'Data',
                                   runtime=None, spawn=custom, spawn_map=(530, 3483, 'Expansion01'))
            with (patch.object(bench.live, 'copies', side_effect=fake_copies),
                  patch.object(bench.live, 'stage_pe')):
                bench.stage(stage_args, 'stormwind', root / 'staged-client', {'runtime': {}})
            tx, ty = bench.stress_route.tile(custom)
            self.assertIsNone(seen_tiles['world'])
            self.assertEqual(seen_tiles['tiles'], {f'{x}_{y}' for x in range(tx - 3, tx + 4) for y in range(ty - 3, ty + 4)})

            # Non-stock cache staging uses the --spawn-map world name (e.g. Expansion01 for Outland).
            outland_spawn = (278.582, 6001.27, 149.0, 0.0)
            (client_src / 'WowClient64.exe').write_bytes(b'MZ' + b'\x00' * 64)
            vklayer_args = Namespace(case='x64-vklayer', client=client_src, data=client_src / 'Data',
                                     runtime=root / 'missing-runtime', spawn=outland_spawn,
                                     spawn_map=(530, 3483, 'Expansion01'), effects=0)
            with (patch.object(bench.live, 'copies', side_effect=fake_copies),
                  patch.object(bench.live, 'stage_pe')):
                try:
                    bench.stage(vklayer_args, 'crowd8', root / 'staged-outland', {'runtime': {}})
                except (OSError, ValueError):
                    pass
            ox, oy = bench.stress_route.tile(outland_spawn)
            self.assertEqual(seen_tiles['world'], 'Expansion01')
            self.assertEqual(seen_tiles['tiles'], {f'{x}_{y}' for x in range(ox - 3, ox + 4) for y in range(oy - 3, oy + 4)})

            # measure() forwards --spawn=X,Y,Z,O and --spawn-map to the loopback server and attempt() records them.
            server_cmd = {}

            def stop_popen(cmd, *a, **kw):
                server_cmd['cmd'] = cmd
                raise ValueError('stop after server command')

            attempt_args = Namespace(
                case='stock-x86', output=root / 'attempt-run', resolution='1280x720', msaa=1, locale='enUS',
                desktop='interactive', render_profile=False, effects=None, keep_client=True,
                d3d11_direct_composite=None, dxvk_adapter=None, validation=False,
                graphics=root / 'graphics.wtf', client=client_src, data=client_src / 'Data',
                runtime=None, maximize=False, spawn=custom, spawn_map=(530, 3483, 'Expansion01'), timeout=60)
            attempt_args.graphics.write_text('SET gxWindow "1"\n', encoding='ascii')
            def fake_stage(_, scene, client, report):
                (client / 'WTF').mkdir(parents=True, exist_ok=True)
                report['runtime_sha256'] = {}

            with (patch.object(bench, 'stage', side_effect=fake_stage),
                  patch.object(bench, 'write_runtime'),
                  patch.object(bench.live, 'graphics_profile', return_value=''),
                  patch.object(bench.subprocess, 'CREATE_NO_WINDOW', 0, create=True),
                  patch.object(bench.subprocess, 'Popen', side_effect=stop_popen),
                  patch.object(sys, 'stdout', new_callable=StringIO)):
                report = bench.attempt(attempt_args, 'stormwind')
            self.assertEqual(report['spawn'], list(custom))
            self.assertEqual(report['spawn_map'], {'id': 530, 'world': 'Expansion01'})
            self.assertIn('--spawn=-9470.717,34.201702,56.96626,5.1194916', server_cmd['cmd'])
            self.assertEqual(server_cmd['cmd'][server_cmd['cmd'].index('--spawn-map') + 1], '530')


if __name__ == '__main__':
    unittest.main()
