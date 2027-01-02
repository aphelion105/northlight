#!/usr/bin/env python3
# northlight-test:
"""Check that route runs and timed walks are compared only when they match."""
from contextlib import redirect_stderr, redirect_stdout
from copy import deepcopy
from io import StringIO
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import compare_gi_ray_query as compare

STOPS = ('ratchet-sun', 'felwood-haze')


def log_text(mode, first=100., solve=.4):
    lines = ['GIRAYQUERY available' if mode == 'on' else 'GIRAYQUERY off: not requested']
    for request in range(1, 4):
        lines += [f'LOCALPROBEGI arrival request={request} first lighting after {first} ms, 9 frames',
                  f'LOCALPROBEGI arrival request={request} complete lighting after {first * 2} ms, 18 frames',
                  f'LOCALPROBEGI measure request={request} arrival={request} static pass done new=32 traced=32 relit=0 '
                  f'eligibleRays=2048 pass=12.8ms timed probes=16 solve={solve:.3f}ms firstHit=0.050ms per probe, '
                  f'control probes=16 solve={solve:.3f}ms per probe, cancellations=0 geometryReplacements=0']
    if mode == 'on':
        lines += ['GIRAYBATCH pass=1 offered=2 probes=1024 supplied=512 discarded=0',
                  'GIRAYTRACE ended builds=1 submitted=2 answered=2']
    return '\n'.join(f'09:00:00.{index:03} [ 1234] {line}' for index, line in enumerate(lines)) + '\n'


def gpu_log_text(mode, first=100., solve=.4):
    """A log of the build that solves whole probes on the GPU: 24 of the 32 traced probes took 2.4 ms there."""
    timing = 'gpuProbes=24 gpuBatches=1 gpu=2.4ms' if mode == 'on' else 'gpuProbes=0 gpuBatches=0 gpu=0.0ms'
    count = 4 if mode == 'on' else 16
    return (log_text(mode, first, solve).replace('eligibleRays=2048', timing).replace(' firstHit=0.050ms', '')
            .replace('probes=16', f'probes={count}'))


def build_result(build, **quality):
    """What the benchmark records for one build: the digests differ, the parsed settings decide."""
    run = result()
    run['runtime_sha256'] = {compare.LAYER: build, 'northlight-quality.ini': build}
    run['settings'] = {'files': {'northlight-quality.ini': build, 'water.ini': 'w'},
                       'quality': {'Effects': '1', 'GIRays': '64', **quality}, 'water': {'Quality': '2'},
                       'overrides': {'quality': {'Effects': '1'}, 'water': {}}}
    return run


def result():
    return {'status': 'PASS', 'resolution': '1920x1080', 'msaa': 1, 'locale': 'enUS', 'desktop': 'private',
            'client_sha256': {'installed': 'a'}, 'runtime_sha256': {'version.dll': 'b'},
            'settings': {'files': {'northlight-quality.ini': 'c'}}, 'graphics_sha256': 'd', 'stress_roster_sha256': 'e',
            'runtime': {'case': 'x64-vklayer', 'adapter': 'GPU'},
            'stress_route': {'complete': True, 'failures': [], 'gameplay': {'p50_ms': 5., 'p95_ms': 8., 'p99_ms': 10.},
                             'checkpoints': [{'checkpoint': name, 'map': 'Kalimdor', 'weather': 'clear', 'intensity': 0,
                                              'world_minute': 720, 'actors': 128, 'roster_sha256': name,
                                              'gameplay_effects': {'GI': {'active_samples': 50}}} for name in STOPS]}}


def server_text(seconds=20):
    return f'STRESS visit=0 phase=ready tick_ns=0 win_tick=0\nSTRESS visit=1 phase=depart tick_ns={seconds * 10**9} win_tick=1\n'


class CompareGiRayQueryTests(unittest.TestCase):
    def runs(self, order=('on', 'off', 'off', 'on', 'on', 'off')):
        return [compare.Run(f'{index}-{mode}', mode, deepcopy(result()), log_text(mode), server_text())
                for index, mode in enumerate(order, 1)]

    def rejected(self, runs, *words):
        found = compare.problems(runs)
        self.assertTrue(any(all(word in problem for word in words) for problem in found), (words, found))

    def test_matched_runs_are_accepted(self):
        self.assertEqual(compare.problems(self.runs()), [])

    def test_different_inputs_are_rejected(self):
        for key, value in (('resolution', '1280x720'), ('msaa', 4), ('client_sha256', {'installed': 'x'}),
                           ('runtime_sha256', {'version.dll': 'x'}), ('settings', {'files': {'northlight-quality.ini': 'x'}}),
                           ('graphics_sha256', 'x'), ('stress_roster_sha256', 'x'), ('runtime', {'adapter': 'other'})):
            with self.subTest(key=key):
                runs = self.runs()
                runs[3].result[key] = value
                self.rejected(runs, '4-on', key)

    def test_different_route_is_rejected(self):
        for change in (lambda stops: stops.pop(), lambda stops: stops.reverse(), lambda stops: stops[0].update(weather='rain'),
                       lambda stops: stops[1].update(roster_sha256='x')):
            runs = self.runs()
            change(runs[1].result['stress_route']['checkpoints'])
            self.rejected(runs, '2-off', 'checkpoints')

    def test_failed_or_partial_route_is_rejected(self):
        runs = self.runs()
        runs[0].result.update(status='FAIL', error='stopped')
        self.rejected(runs, '1-on', 'stopped')
        runs = self.runs()
        runs[0].result['stress_route']['complete'] = False
        self.rejected(runs, '1-on', 'did not finish')

    def test_a_stop_without_gi_is_rejected(self):
        runs = self.runs()
        runs[2].result['stress_route']['checkpoints'][1]['gameplay_effects']['GI']['active_samples'] = 0
        self.rejected(runs, '3-off', 'felwood-haze', 'GI')

    def test_a_slower_route_is_rejected(self):
        runs = self.runs()
        runs[4].server = server_text(30)
        self.rejected(runs, '5-on', 'seconds')

    def test_ray_query_in_the_wrong_state_is_rejected(self):
        for index, log, word in ((1, log_text('on'), '2-off'), (0, log_text('off'), '1-on'),
                                 (0, log_text('on').replace('supplied=512', 'supplied=0'), 'no GPU'),
                                 (0, log_text('on').replace('answered=2', 'answered=1'), 'unanswered')):
            with self.subTest(word=word):
                runs = self.runs()
                runs[index].log = log
                self.rejected(runs, word)

    def test_missing_measurements_are_rejected(self):
        runs = self.runs()
        runs[5].log = runs[5].log.replace('complete lighting', 'other lighting')
        self.rejected(runs, '6-off', 'complete lighting')

    def test_too_few_or_uneven_runs_are_rejected(self):
        self.rejected(self.runs(('on', 'off')), 'at least 3')
        self.rejected(self.runs(('on', 'off', 'on', 'off', 'on', 'off', 'on')), 'same number')

    def test_runs_that_do_not_alternate_are_rejected(self):
        self.rejected(self.runs(('on', 'on', 'on', 'off', 'off', 'off')), 'alternate')

    def test_only_a_gap_beyond_run_variation_counts(self):
        self.assertEqual(compare.verdict([1, 2, 3], [4, 5, 6]), 'faster')
        self.assertEqual(compare.verdict([4, 5, 6], [1, 2, 3]), 'slower')
        self.assertEqual(compare.verdict([1, 2, 4], [3, 5, 6]), 'no clear difference')
        self.assertEqual(compare.verdict([3, 3, 3], [3, 3, 3]), 'no clear difference')

    def test_a_repeatable_gap_under_two_percent_does_not_count(self):
        self.assertEqual(compare.verdict([254.9, 255.3, 256.], [252.3, 253., 253.8]), 'no clear difference')
        self.assertEqual(compare.verdict([98.4, 98.5, 98.6], [99.9, 100., 100.1]), 'no clear difference')
        self.assertEqual(compare.verdict([102.4, 102.5, 102.6], [99.9, 100., 100.1]), 'slower')
        self.assertEqual(compare.verdict([97.4, 97.5, 97.6], [99.9, 100., 100.1]), 'faster')

    def test_selection_needs_faster_lighting_without_a_regression(self):
        rows = {name: {'verdict': 'no clear difference'} for name in compare.METRICS}
        self.assertFalse(compare.supports_automatic(rows))
        rows['complete lighting median ms']['verdict'] = 'faster'
        self.assertTrue(compare.supports_automatic(rows))
        rows['first lighting median ms']['verdict'] = 'slower'
        self.assertFalse(compare.supports_automatic(rows))

    def test_pairs_swap_which_mode_goes_first(self):
        self.assertEqual(compare.order(3), ['on', 'off', 'off', 'on', 'on', 'off'])

    def test_saved_runs_are_compared_without_the_game(self):
        with TemporaryDirectory() as temporary, redirect_stdout(StringIO()):
            for run in self.runs():
                folder = Path(temporary) / run.name / 'x64-vklayer/stress-route'
                folder.mkdir(parents=True)
                (folder / 'result.json').write_text(json.dumps(run.result), encoding='utf-8')
                (folder / 'northlight.vulkan.log').write_text(run.log, encoding='utf-8')
                (folder / 'server.log').write_text(run.server, encoding='utf-8')
            self.assertEqual(compare.compare(Path(temporary)), 0)
            saved = json.loads((Path(temporary) / 'comparison.json').read_text(encoding='utf-8'))
            self.assertEqual(saved['problems'], [])
            self.assertEqual(set(saved['metrics']), set(compare.METRICS))
            (folder / 'server.log').write_text(server_text(60), encoding='utf-8')
            self.assertEqual(compare.compare(Path(temporary)), 1)
            saved = json.loads((Path(temporary) / 'comparison.json').read_text(encoding='utf-8'))
            self.assertNotIn('metrics', saved)

    def test_gpu_batches_count_once_in_the_solve_time(self):
        for log, solve in ((log_text('on'), .4), (gpu_log_text('on'), (8 * .4 + 2.4) / 32), (gpu_log_text('off'), .4)):
            with self.subTest(solve=solve):
                run = compare.Run('1-on', 'on', result(), log, server_text())
                self.assertEqual([row[0] for row in compare.passes(run)], [32] * 3)
                self.assertAlmostEqual(compare.METRICS['solve ms per probe'](run), solve)
                self.assertAlmostEqual(compare.METRICS['pass ms per probe'](run), .4)


DEVICE = '09:00:00.000 [ 1234] DEVICE 1f gpu="Test GPU" vendor=10de device=2206 driver=8fc18000 api=1.3.280\n'


class CompareBuildsTests(unittest.TestCase):
    def build(self, name, log, first, **quality):
        return [compare.Run(f'{index}-{mode}', mode, build_result(name, **quality), DEVICE + log(mode, first), server_text())
                for index, mode in enumerate(compare.order(3), 1)]

    def setUp(self):
        self.candidate = self.build('new', gpu_log_text, 80., GIRayQuery='0')
        self.baseline = self.build('old', log_text, 100.)

    def rejected(self, *words):
        found = compare.build_problems(self.candidate, self.baseline)
        self.assertTrue(any(all(word in problem for word in words) for problem in found), (words, found))

    def each(self, runs, change):
        for run in runs:
            change(run)

    def test_builds_with_equal_settings_and_different_digests_match(self):
        self.assertEqual(compare.build_problems(self.candidate, self.baseline), [])

    def test_key_case_does_not_matter(self):
        self.each(self.candidate, lambda run: run.result['settings'].update(
            quality={'effects': '1', 'girays': '64', 'girayquery': '0'}))
        self.assertEqual(compare.build_problems(self.candidate, self.baseline), [])

    def test_one_different_setting_is_rejected(self):
        for section, key, value in (('quality', 'GIRays', '128'), ('quality', 'GIRayQuery', '1'), ('quality', 'New', '1'),
                                    ('water', 'Quality', '3'), ('files', 'water.ini', 'x'),
                                    ('overrides', 'quality', {'Effects': '0'})):
            with self.subTest(section=section, key=key):
                self.setUp()
                self.each(self.candidate, lambda run: run.result['settings'][section].update({key: value}))
                self.rejected('candidate 1-on', 'baseline 1-on', 'settings')

    def test_missing_settings_are_rejected(self):
        self.each(self.baseline, lambda run: run.result['settings'].pop('quality'))
        self.rejected('baseline 1-on', 'quality settings')

    def test_different_inputs_are_rejected(self):
        for key, value in (('resolution', '1280x720'), ('client_sha256', {'installed': 'x'}), ('graphics_sha256', 'x'),
                           ('stress_roster_sha256', 'x'), ('runtime', {'case': 'x64-vklayer', 'presentation': 'HDR'})):
            with self.subTest(key=key):
                self.setUp()
                self.each(self.candidate, lambda run: run.result.update({key: value}))
                self.rejected('candidate 1-on', key)

    def test_different_checkpoints_or_duration_are_rejected(self):
        self.each(self.candidate, lambda run: run.result['stress_route']['checkpoints'].reverse())
        self.rejected('checkpoints')
        self.setUp()
        self.each(self.candidate, lambda run: setattr(run, 'server', server_text(22)))
        self.rejected('candidate 1-on', '22.0 seconds', '20.0')

    def test_different_or_unknown_hardware_is_rejected(self):
        for old, new, words in (('driver=8fc18000', 'driver=90000000', ('hardware',)), ('Test GPU', 'Other', ('hardware',)),
                                (DEVICE, '', ('candidate 1-on', 'driver'))):
            with self.subTest(new=new):
                self.setUp()
                self.each(self.candidate, lambda run: setattr(run, 'log', run.log.replace(old, new)))
                self.rejected(*words)

    def test_each_set_is_validated_on_its_own(self):
        self.baseline[3].result['msaa'] = 4
        self.rejected('baseline', '4-on', 'msaa')
        self.setUp()
        self.candidate[0].log = self.candidate[0].log.replace('answered=2', 'answered=1')
        self.rejected('candidate', '1-on', 'unanswered')
        self.setUp()
        self.baseline[0].log = self.baseline[0].log.replace('supplied=512', 'supplied=0')
        self.rejected('baseline', '1-on', 'no GPU')

    def test_different_run_counts_are_rejected(self):
        self.candidate += [compare.Run('7-off', 'off', *self.extra(1)), compare.Run('8-on', 'on', *self.extra(0))]
        self.rejected('4', '3')

    def extra(self, index):
        run = self.candidate[index]
        return run.result, run.log, run.server

    def test_a_fallback_is_rejected(self):
        for line in ('GIRAYINDEX revision=3 on the CPU: over budget', 'GIRAYTRACE off: revision=3 submit failed',
                     'GIRAYTRACE off: submit failed'):
            for name in ('candidate', 'baseline'):
                with self.subTest(line=line, name=name):
                    self.setUp()
                    getattr(self, name)[3].log += f'09:00:01.000 [ 1234] {line}\n'
                    self.rejected(f'{name} 4-on', line)

    def test_a_cpu_run_may_log_its_own_solver(self):
        self.candidate[1].log += '09:00:01.000 [ 1234] GIRAYINDEX revision=3 on the CPU: GIFastBVH=0\n'
        self.assertEqual(compare.build_problems(self.candidate, self.baseline), [])

    def test_an_arrival_that_never_completed_is_rejected(self):
        line = '09:00:01.000 [ 1234] LOCALPROBEGI arrival request=9 {}\n'
        self.candidate[0].log += line.format('first lighting after 90.0 ms, 9 frames')
        self.rejected('candidate 1-on', 'request 9')
        self.candidate[0].log += line.format('superseded before complete lighting')
        self.assertEqual(compare.build_problems(self.candidate, self.baseline), [])

    def test_a_run_without_gpu_probes_in_its_timing_is_rejected(self):
        self.candidate[0].log = self.candidate[0].log.replace('gpuProbes=24', 'gpuProbes=0')
        self.rejected('candidate 1-on', 'GPU probe')

    def test_swapped_or_equal_builds_are_rejected(self):
        self.candidate, self.baseline = self.baseline, self.candidate
        self.rejected('swapped')
        self.baseline = self.candidate
        self.rejected('same build')
        self.setUp()
        self.each(self.baseline, lambda run: run.result['runtime_sha256'].pop(compare.LAYER))
        self.rejected('baseline', 'build')

    def test_acceptance_needs_faster_complete_lighting_and_no_slower_frame(self):
        rows = {name: {'verdict': 'no clear difference'} for name in compare.BUILD_VERDICTS}
        self.assertFalse(compare.build_accepted(rows))
        rows['complete lighting median ms']['verdict'] = 'faster'
        self.assertTrue(compare.build_accepted(rows))
        for name in ('frame p50 ms', 'frame p95 ms', 'frame p99 ms'):
            with self.subTest(name=name):
                self.assertFalse(compare.build_accepted({**rows, name: {'verdict': 'slower'}}))

    def save(self, folder, runs):
        for run in runs:
            target = folder / run.name / compare.RESULT
            target.mkdir(parents=True)
            (target / 'result.json').write_text(json.dumps(run.result), encoding='utf-8')
            (target / 'northlight.vulkan.log').write_text(run.log, encoding='utf-8')
            (target / 'server.log').write_text(run.server, encoding='utf-8')

    def saved_comparison(self):
        """Run the command on saved folders and return its exit code, report, output and the baseline's own files."""
        with TemporaryDirectory() as temporary, redirect_stdout(StringIO()) as output:
            candidate, baseline = Path(temporary) / 'new', Path(temporary) / 'old'
            self.save(candidate, self.candidate)
            self.save(baseline, self.baseline)
            (candidate / 'comparison.json').write_text('kept', encoding='utf-8')
            with mock.patch.object(sys, 'argv', ['compare', str(candidate), '--compare-only', '--baseline', str(baseline)]):
                code = compare.main()
            self.assertEqual((candidate / 'comparison.json').read_text(encoding='utf-8'), 'kept')
            self.assertEqual([path for path in baseline.iterdir() if path.is_file()], [])
            report = json.loads((candidate / 'baseline-comparison.json').read_text(encoding='utf-8'))
            return code, report, output.getvalue()

    def test_a_faster_build_is_accepted(self):
        code, report, output = self.saved_comparison()
        self.assertEqual((code, report['problems'], report['accepted']), (0, [], True))
        self.assertEqual(set(report['metrics']), set(compare.METRICS))
        self.assertEqual(report['metrics']['complete lighting median ms'],
                         {'candidate': [160.] * 3, 'baseline': [200.] * 3, 'verdict': 'faster'})
        self.assertNotIn('verdict', report['metrics']['first lighting median ms'])
        self.assertNotIn('supports_automatic', report)
        self.assertIn('first lighting p90 ms', output)

    def test_only_first_lighting_slower_is_still_accepted(self):
        self.each(self.candidate, lambda run: setattr(run, 'log', run.log.replace('first lighting after 80.0', 'first lighting after 150.0')))
        self.assertEqual(self.saved_comparison()[0], 0)

    def test_equal_lighting_or_a_slower_frame_is_not_accepted(self):
        self.candidate = self.build('new', gpu_log_text, 100.)
        code, report, _ = self.saved_comparison()
        self.assertEqual((code, report['problems'], report['accepted']), (1, [], False))
        self.setUp()
        self.each(self.candidate, lambda run: run.result['stress_route']['gameplay'].update(p99_ms=10.3))
        code, report, _ = self.saved_comparison()
        self.assertEqual((code, report['metrics']['frame p99 ms']['verdict'], report['accepted']), (1, 'slower', False))

    def test_unmatched_builds_are_not_compared(self):
        self.each(self.candidate, lambda run: run.result.update(resolution='1280x720'))
        code, report, _ = self.saved_comparison()
        self.assertEqual(code, 1)
        self.assertTrue(report['problems'])
        self.assertNotIn('metrics', report)

    def test_the_baseline_needs_saved_runs(self):
        with TemporaryDirectory() as temporary, redirect_stderr(StringIO()) as errors:
            for arguments in ([temporary, '--baseline', temporary], [temporary, '--compare-only', '--baseline', temporary + '/none']):
                with mock.patch.object(sys, 'argv', ['compare', *arguments]), self.assertRaises(SystemExit) as stopped:
                    compare.main()
                self.assertEqual(stopped.exception.code, 2)
            self.assertIn('--baseline needs --compare-only', errors.getvalue())


WALK_START = 9 * 3600 + 45
CHECKPOINTS = (('start', 0), ('30', 30), ('60', 60), ('end', 121))


def prepared(revision, ms, *extra):
    """The line of the old build, or of the new one when its capture, conversion and recording times are given."""
    if extra:
        return (f'GIRAYINDEX revision={revision} prepared built=3 reused=40 instances=90 total=80.0 MB in {ms:.1f} ms '
                'capture={:.3f} convert={:.3f} record={:.3f} ms'.format(*extra))
    return (f'GIRAYINDEX revision={revision} prepared triangles=900 input=1.0 index=2.0 scratch=3.0 total=6.0 MB '
            f'in {ms:.1f} ms')


def solved(revision):
    return [f'GIRAYBATCH pass={revision} offered=1 probes=512 supplied=512 discarded=0',
            f'LOCALPROBEGI measure request={revision} arrival={revision} static pass done new=520 traced=520 relit=0 pass=12.8ms '
            f'cancellations=0 geometryReplacements={revision - 1}']


def walk_text(*events, start=WALK_START):
    """A layer log. Each event is seconds from the start of the walk and its lines."""
    lines = ['GIRAYQUERY available']
    timed = [(-45, line) for line in lines] + [(at, line) for at, text in events for line in ([text] if isinstance(text, str) else text)]
    timed.append((125, 'GIRAYTRACE ended builds=4 submitted=4 answered=4'))
    text = ''
    for at, line in timed:
        ms = round((start + at) * 1000) % 86_400_000
        text += f'{ms // 3_600_000:02}:{ms // 60_000 % 60:02}:{ms // 1000 % 60:02}.{ms % 1000:03} [ 1234] {line}\n'
    return text


class CompareWalksTests(unittest.TestCase):
    def walk(self, name, build, log, **quality):
        events = [{'seconds': 0, 'key': 'forward', 'action': 'down'}, {'seconds': 120, 'key': 'forward', 'action': 'up'}]
        settings = build_result(build, **quality)['settings']
        manifest = {'status': 'COMPLETE', 'scene': 'ratchet', 'route': {'events': events}, 'route_sha256': 'r', 'build_id': build,
                    'events': [{**event, 'actual_seconds': event['seconds'] + .01} for event in events],
                    'start': {'log_time': '09:00:45.000', 'tick_ns': 10**9}, 'end': {'log_time': '09:02:45.000', 'tick_ns': 121 * 10**9},
                    'positions': [{'checkpoint': mark, 'tick_ns': 0, 'position': [7. * at, 0., 93.], 'facing': 3.14}
                                  for mark, at in CHECKPOINTS],
                    'case': 'x64-vklayer', 'resolution': '1920x1080', 'hardware': {'gpu': 'Test GPU'}, 'driver': '94c50000',
                    'weather': 'clear', 'gi_ray_query': 'on', 'client_sha256': {'installed': 'a'},
                    'runtime_sha256': {compare.LAYER: build}, 'settings': settings}
        return compare.Run(name, 'on', manifest, log, '')

    def setUp(self):
        # Per update 10, 20 and 30 ms on the new build and 20, 40 and 60 ms on the old one.
        new = walk_text((-20, prepared(1, 900., 1, 1, 1)), (-19, solved(1)),
                        *((at, [prepared(at, at - 3., 1, 1.5, .5), *solved(at)]) for at in (10, 20, 30)))
        old = walk_text((-20, prepared(1, 900.)), (-19, solved(1)), *((at, [prepared(at, at * 2.), *solved(at)]) for at in (10, 20, 30)))
        self.candidate = [self.walk(f'{index}-new', 'new', new, GIRayQuery='0') for index in (2, 4, 10)]
        self.baseline = [self.walk(f'{index}-old', 'old', old) for index in (1, 3, 9)]

    def rejected(self, *words):
        found = compare.walk_build_problems(self.candidate, self.baseline)
        self.assertTrue(any(all(word in problem for word in words) for problem in found), (words, found))

    def each(self, runs, change):
        for run in runs:
            change(run)

    def edit_log(self, runs, old, new):
        for run in runs:
            self.assertIn(old, run.log)
            run.log = run.log.replace(old, new)

    def test_matched_walks_are_accepted(self):
        self.assertEqual(compare.walk_build_problems(self.candidate, self.baseline), [])

    def test_every_part_of_the_preparation_counts(self):
        self.assertEqual(compare.preparations(self.candidate[0]), {10: 10., 20: 20., 30: 30.})
        self.assertEqual(compare.preparations(self.baseline[0]), {10: 20., 20: 40., 30: 60.})

    def test_split_preparations_add_up_and_the_warmup_does_not_count(self):
        run = self.candidate[0]
        run.log = walk_text((-.001, prepared(2, 50., 0, 0, 0)), (0, prepared(3, 1., 2, 3, 4)), (1, prepared(3, 5., 0, 0, 1)),
                            (2, prepared(2, 7., 0, 0, 1)), (120, prepared(4, 8., 0, 0, 1)), (120.001, prepared(5, 9., 0, 0, 1)))
        self.assertEqual(compare.preparations(run), {3: 16., 4: 9.})

    def test_a_walk_past_midnight_keeps_its_window(self):
        run = self.candidate[0]
        run.result['start']['log_time'] = '23:59:00.000'
        run.log = walk_text((-5, prepared(1, 50., 0, 0, 0)), (30, prepared(2, 5., 0, 0, 0)), (90, prepared(3, 6., 0, 0, 0)),
                            start=86400 - 60)
        self.assertEqual(compare.preparations(run), {2: 5., 3: 6.})

    def test_interrupted_or_missing_walks_are_rejected(self):
        self.candidate[1].result.update(status='INTERRUPTED', reason='the game window lost focus')
        self.rejected('candidate 4-new', 'lost focus')
        self.setUp()
        self.baseline[2].result = {}
        self.rejected('baseline 9-old', 'no walk-manifest.json')
        self.setUp()
        self.baseline[0].log = ''
        self.rejected('baseline 1-old', 'log is missing or empty')

    def test_too_few_or_uneven_walks_are_rejected(self):
        self.candidate.pop()
        self.rejected('at least 3', '2 and 3')
        self.baseline.pop()
        self.rejected('at least 3', '2 and 2')

    def test_missing_measurements_are_rejected(self):
        for name, old, new, word in (
                ('candidate', ' capture=1.000 convert=1.500 record=0.500 ms', '', 'incomplete'),
                ('baseline', ' in 40.0 ms', '', 'incomplete'),
                ('candidate', 'GIRAYINDEX revision=20 prepared', 'other', 'revision 20 got GPU results'),
                ('baseline', 'GIRAYINDEX revision=20 prepared', 'other', 'revision 20 got GPU results'),
                ('candidate', 'geometryReplacements=29', '', 'does not name'),
                ('candidate', 'supplied=512', 'supplied=0', 'no GPU result'),
                ('candidate', 'answered=4', 'answered=3', 'unanswered'),
                ('baseline', 'GIRAYQUERY available', 'GIRAYQUERY off: not requested', 'not available')):
            with self.subTest(name=name, old=old):
                self.setUp()
                run = getattr(self, name)[0]
                self.edit_log([run], old, new)
                self.rejected(f'{name} {run.name}', word)
        self.setUp()
        self.candidate[0].log = walk_text((-20, prepared(1, 9., 1, 1, 1)), (-19, solved(1)))
        self.rejected('candidate 2-new', 'no geometry update')

    def test_a_fallback_is_rejected(self):
        for line in ('GIRAYINDEX revision=20 on the CPU: over budget', 'GIRAYTRACE off: revision=3 submit failed'):
            for name in ('candidate', 'baseline'):
                with self.subTest(line=line, name=name):
                    self.setUp()
                    getattr(self, name)[1].log += f'09:01:00.000 [ 1234] {line}\n'
                    self.rejected(name, line)

    def test_swapped_or_equal_builds_are_rejected(self):
        self.candidate, self.baseline = self.baseline, self.candidate
        self.rejected('swapped')
        self.baseline = self.candidate
        self.rejected('same build')
        self.setUp()
        self.candidate[1].result['runtime_sha256'] = {compare.LAYER: 'other'}
        self.rejected('candidate 4-new', 'runtime_sha256')

    def test_different_inputs_are_rejected(self):
        for key, value in (('scene', 'crowd8'), ('route_sha256', 'x'), ('resolution', '1280x720'), ('weather', 'rain'), ('driver', 'x'),
                           ('hardware', {'gpu': 'Other'}), ('client_sha256', {'installed': 'x'})):
            with self.subTest(key=key):
                self.setUp()
                self.each(self.candidate, lambda run: run.result.update({key: value}))
                self.rejected('candidate and baseline', key)
                self.setUp()
                self.baseline[2].result[key] = value
                self.rejected('baseline 9-old', key)
        self.setUp()
        self.candidate[0].result['gi_ray_query'] = 'off'
        self.rejected('candidate 2-new', 'ray query')

    def test_only_the_setting_values_have_to_match_across_builds(self):
        for section, key, value in (('quality', 'GIRays', '128'), ('quality', 'GIRayQuery', '1'), ('files', 'water.ini', 'x')):
            with self.subTest(section=section, key=key):
                self.setUp()
                self.each(self.candidate, lambda run: run.result['settings'][section].update({key: value}))
                self.rejected('candidate and baseline', 'settings')
        self.setUp()
        self.baseline[0].result['settings'].pop('quality')
        self.rejected('baseline 1-old', 'quality settings')

    def test_different_timing_is_rejected(self):
        self.candidate[0].result['events'][1]['actual_seconds'] = 120.3
        self.rejected('candidate 2-new', 'forward up', '120.30')
        self.setUp()
        self.candidate[0].result['events'].pop()
        self.rejected('candidate 2-new', 'not every key')
        self.setUp()
        self.baseline[0].result['end']['tick_ns'] += 10**9
        self.rejected('baseline 1-old', '121.00 seconds')

    def test_positions_may_differ_only_a_little(self):
        place = self.candidate[1].result['positions']
        place[2]['position'][1] = 16.
        place[2]['facing'] = -3.14   # the same way as 3.14, one turn apart
        self.assertEqual(compare.walk_build_problems(self.candidate, self.baseline), [])
        place[2]['position'][1] = 16.1
        self.rejected('candidate 4-new and baseline 3-old', 'positions at 60', '16.1 yards')
        place[2]['facing'] = 2.9
        self.rejected('candidate 4-new and baseline 3-old', 'facings at 60')
        place.pop()
        self.rejected('candidate 4-new and baseline 3-old', 'checkpoints')

    def saved_comparison(self):
        with TemporaryDirectory() as temporary, redirect_stdout(StringIO()) as output:
            folders = Path(temporary) / 'new', Path(temporary) / 'old'
            for folder, runs in zip(folders, (self.candidate, self.baseline)):
                for run in runs:
                    target = folder / run.name / 'x64-vklayer/ratchet'
                    target.mkdir(parents=True)
                    (target / 'walk-manifest.json').write_text(json.dumps(run.result), encoding='utf-8')
                    (target / 'northlight.vulkan.log').write_text(run.log, encoding='utf-8')
            with mock.patch.object(sys, 'argv', ['compare', str(folders[0]), '--walk-compare', '--baseline', str(folders[1])]):
                code = compare.main()
            self.assertEqual([path for path in folders[1].iterdir() if path.is_file()], [])
            return code, json.loads((folders[0] / 'walk-comparison.json').read_text(encoding='utf-8')), output.getvalue()

    def test_a_lower_median_is_accepted(self):
        code, report, output = self.saved_comparison()
        self.assertEqual((code, report['problems'], report['accepted']), (0, [], True))
        self.assertEqual(report['candidate'], ['2-new', '4-new', '10-new'])
        self.assertEqual(report['total']['candidate'], {'updates': 9, 'median_ms': 20., 'p90_ms': 30., 'min_ms': 10., 'max_ms': 30.})
        self.assertEqual([walk['median_ms'] for walk in report['walks']['baseline']], [40.] * 3)
        self.assertEqual(report['walks']['candidate'][2]['revisions'], {'10': 10., '20': 20., '30': 30.})
        self.assertIn('slightly favours the baseline', report['note'])
        self.assertIn(report['note'], output)

    def test_an_equal_or_higher_median_is_not_accepted(self):
        for ms, accepted in (('36.9', True), ('37.0', False), ('37.1', False)):
            with self.subTest(ms=ms):
                self.setUp()
                self.edit_log(self.candidate, 'in 17.0 ms', f'in {ms} ms')
                self.edit_log(self.candidate, 'in 27.0 ms', 'in 90.0 ms')
                code, report, _ = self.saved_comparison()
                self.assertEqual((code, report['problems'], report['accepted']), (int(not accepted), [], accepted))

    def test_unmatched_walks_are_not_compared(self):
        self.candidate[0].result['status'] = 'FAILED'
        code, report, _ = self.saved_comparison()
        self.assertEqual((code, report['accepted']), (1, False))
        self.assertTrue(report['problems'])
        self.assertNotIn('total', report)

    def test_walk_compare_needs_a_baseline_only(self):
        with TemporaryDirectory() as temporary, redirect_stderr(StringIO()) as errors:
            for arguments in (['--walk-compare'], ['--walk-compare', '--compare-only', '--baseline', temporary]):
                with mock.patch.object(sys, 'argv', ['compare', temporary, *arguments]), self.assertRaises(SystemExit) as stopped:
                    compare.main()
                self.assertEqual(stopped.exception.code, 2)
            self.assertIn('--walk-compare needs --baseline', errors.getvalue())


if __name__ == '__main__':
    unittest.main()
