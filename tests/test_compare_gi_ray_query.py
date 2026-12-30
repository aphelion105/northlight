#!/usr/bin/env python3
# northlight-test:
"""Check that ray-query and CPU route runs are compared only when they match."""
from contextlib import redirect_stdout
from copy import deepcopy
from io import StringIO
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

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


if __name__ == '__main__':
    unittest.main()
