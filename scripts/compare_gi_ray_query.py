#!/usr/bin/env python3
"""Compare probe GI with Vulkan ray queries and on the CPU, or between two builds, over the automated stress route
or timed walks."""
import argparse
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys

SCRIPTS = Path(__file__).resolve().parent
RESULT = Path('x64-vklayer/stress-route')
MINIMUM_PER_MODE = 3
ROUTE_TOLERANCE = .05
SMALLEST_DIFFERENCE = .02
INPUTS = ('resolution', 'msaa', 'locale', 'desktop', 'client_sha256', 'runtime_sha256', 'settings', 'graphics_sha256',
          'stress_roster_sha256', 'runtime')
STOP_FIELDS = ('checkpoint', 'map', 'weather', 'intensity', 'world_minute', 'actors', 'roster_sha256')
MODES = {'on': 'ray query', 'off': 'CPU'}
LAYER = 'northlight/northlight.vulkan.dll'
QUALITY = 'northlight-quality.ini'
BUILD_VERDICTS = ('complete lighting median ms', 'frame p50 ms', 'frame p95 ms', 'frame p99 ms')
WALK_INPUTS = ('scene', 'route_sha256', 'case', 'resolution', 'msaa', 'locale', 'desktop', 'effects_requested', 'evidence_family',
               'weather', 'world_minute', 'gi_ray_query', 'client_sha256', 'graphics_sha256', 'hardware', 'driver')
WALK_SECONDS = .25   # key presses and the whole walk
WALK_YARDS = 16      # half the distance after which the layer loads the geometry around the player again
WALK_RADIANS = .2
PREPARED = re.compile(r'GIRAYINDEX revision=(\d+) prepared (?:triangles=\d+ .* MB in ([\d.]+) ms|'
                      r'built=\d+ .* MB in ([\d.]+) ms capture=([\d.]+) convert=([\d.]+) record=([\d.]+) ms)$')


@dataclass
class Run:
    name: str
    mode: str
    result: dict
    log: str
    server: str


def order(pairs):
    """Swap the first mode in each pair, so drift such as a warming GPU does not favour one mode."""
    return [mode for pair in range(pairs) for mode in (('on', 'off') if pair % 2 == 0 else ('off', 'on'))]


def arrivals(run, stage):
    return sorted(float(ms) for ms in re.findall(rf'LOCALPROBEGI arrival request=\d+ {stage} lighting after ([\d.]+) ms', run.log))


def passes(run):
    """Traced probes, pass milliseconds and solve milliseconds of every static pass that traced something."""
    # Builds that solve whole probes on the GPU log that time apart. Older ones have it in the solve time already.
    pattern = (r'LOCALPROBEGI measure .* traced=(\d+) .*?(?:gpuBatches=\d+ gpu=([\d.]+)ms )?pass=([\d.]+)ms '
               r'timed probes=(\d+) solve=([\d.]+)ms .*control probes=(\d+) solve=([\d.]+)ms')
    return [(int(traced), float(ms), int(timed) * float(timed_ms) + int(control) * float(control_ms) + float(gpu or 0))
            for traced, gpu, ms, timed, timed_ms, control, control_ms in re.findall(pattern, run.log) if int(traced)]


def per_probe(run, column):
    rows = passes(run)
    return sum(row[column] for row in rows) / sum(row[0] for row in rows)


def percentile(values, share):
    return values[int(share * (len(values) - 1))]


METRICS = {
    'first lighting median ms': lambda run: median(arrivals(run, 'first')),
    'first lighting p90 ms': lambda run: percentile(arrivals(run, 'first'), .9),
    'complete lighting median ms': lambda run: median(arrivals(run, 'complete')),
    'complete lighting p90 ms': lambda run: percentile(arrivals(run, 'complete'), .9),
    'solve ms per probe': lambda run: per_probe(run, 2),
    'pass ms per probe': lambda run: per_probe(run, 1),
    'frame p50 ms': lambda run: run.result['stress_route']['gameplay']['p50_ms'],
    'frame p95 ms': lambda run: run.result['stress_route']['gameplay']['p95_ms'],
    'frame p99 ms': lambda run: run.result['stress_route']['gameplay']['p99_ms'],
}


def route_seconds(run):
    ticks = {phase: int(tick) for phase, tick in re.findall(r'^STRESS visit=\d+ phase=(\w+) tick_ns=(\d+)', run.server, re.M)
             if phase == 'depart'}
    start = re.search(r'^STRESS visit=0 phase=ready tick_ns=(\d+)', run.server, re.M)
    return (ticks['depart'] - int(start[1])) / 1e9 if start and ticks else None


def ray_query_problems(run):
    supplied = sum(map(int, re.findall(r'GIRAYBATCH .* supplied=(\d+)', run.log)))
    if run.mode == 'off':
        if 'GIRAYQUERY off: not requested' not in run.log or supplied:
            yield 'the CPU run did not have ray query off'
        return
    ended = re.search(r'GIRAYTRACE ended builds=\d+ submitted=(\d+) answered=(\d+)', run.log)
    if 'GIRAYQUERY available' not in run.log:
        yield 'ray query was not available'
    elif not supplied:
        yield 'no GPU result reached a probe'
    elif not ended or ended[1] != ended[2]:
        yield 'GPU batches were left unanswered'


def run_problems(run):
    """What makes one run unusable on its own."""
    if run.result.get('status') != 'PASS':
        yield f"the route failed: {run.result.get('error', 'no result')}"
        return
    route = run.result['stress_route']
    if not route['complete'] or route['failures']:
        yield 'the route did not finish'
    for stop in route['checkpoints']:
        if not stop['gameplay_effects']['GI']['active_samples']:
            yield f"{stop['checkpoint']} never showed GI"
    if route_seconds(run) is None:
        yield 'the route has no start or end time'
    yield from ray_query_problems(run)
    for stage in ('first', 'complete'):
        if not arrivals(run, stage):
            yield f'no {stage} lighting was measured'
    if not passes(run):
        yield 'no probe pass was measured'


def identity(run):
    """Everything that has to be equal in two comparable runs. Draw counts depend on the frame rate."""
    inputs = {key: run.result.get(key) for key in INPUTS}
    inputs['runtime'] = {key: value for key, value in (inputs['runtime'] or {}).items() if not key.endswith('_draws')}
    inputs['checkpoints'] = [[stop.get(field) for field in STOP_FIELDS] for stop in run.result['stress_route']['checkpoints']]
    return inputs


def problems(runs):
    """Every reason these runs cannot be compared, or an empty list."""
    found = []
    counts = [sum(run.mode == mode for run in runs) for mode in MODES]
    if min(counts) < MINIMUM_PER_MODE:
        found.append(f'each mode needs at least {MINIMUM_PER_MODE} runs, found {counts[0]} ray query and {counts[1]} CPU')
    if counts[0] != counts[1]:
        found.append(f'both modes need the same number of runs, found {counts[0]} ray query and {counts[1]} CPU')
    if any(first.mode == second.mode for first, second in zip(runs[::2], runs[1::2])):
        found.append('the runs do not alternate between ray query and CPU')
    broken = [f'{run.name}: {problem}' for run in runs for problem in run_problems(run)]
    if broken or not runs:
        return found + broken
    expected = identity(runs[0])
    for run in runs[1:]:
        found += [f'{run.name}: {key} differs from {runs[0].name}' for key, value in identity(run).items() if value != expected[key]]
    usual = median(map(route_seconds, runs))
    for run in runs:
        if abs(route_seconds(run) - usual) > ROUTE_TOLERANCE * usual:
            found.append(f'{run.name}: the route took {route_seconds(run):.1f} seconds, the other runs about {usual:.1f}')
    return found


def hardware(run):
    return sorted(set(re.findall(r'DEVICE \w+ (gpu="[^"]*" vendor=\w+ device=\w+ driver=\w+)', run.log)))


def solves_whole_probes(run):
    return 'gpuBatches=' in run.log


def quality_values(section):
    """Setting names in any case. A build without GIRayQuery behaves as if it were off."""
    return {'girayquery': '0', **{key.lower(): value for key, value in section.items()}}


def build_settings(run):
    settings = run.result['settings']
    overrides = settings.get('overrides') or {}
    return {**settings, 'files': {name: digest for name, digest in settings['files'].items() if name != QUALITY},
            'quality': quality_values(settings['quality']),
            'overrides': {**overrides, 'quality': quality_values(overrides.get('quality') or {})}}


def build_identity(run):
    """Like identity(), without what always differs between two builds."""
    inputs = identity(run)
    del inputs['runtime_sha256']
    return {**inputs, 'settings': build_settings(run), 'hardware': hardware(run)}


def settings_problems(run):
    settings = run.result.get('settings') or {}
    if not settings.get('files') or not settings.get('quality'):
        yield 'the quality settings were not recorded'


def fallback_problems(run):
    for reason in dict.fromkeys(re.findall(r'GIRAYINDEX revision=\d+ on the CPU: .*|GIRAYTRACE off: .*', run.log)):
        yield f'the CPU took over: {reason}'


def build_run_problems(run):
    """What makes a ray-query run unusable for comparing builds, beyond what run_problems() checks."""
    yield from settings_problems(run)
    if not (run.result.get('runtime_sha256') or {}).get(LAYER):
        yield 'the build of the Vulkan layer was not recorded'
    if not hardware(run):
        yield 'the log names no graphics card and driver'
    yield from fallback_problems(run)
    ended = set(re.findall(r'LOCALPROBEGI arrival request=(\d+) (?:complete lighting|superseded)', run.log))
    for request in re.findall(r'LOCALPROBEGI arrival request=(\d+) first lighting', run.log):
        if request not in ended:
            yield f'the lighting of request {request} never completed'
    if solves_whole_probes(run) and not sum(map(int, re.findall(r'LOCALPROBEGI measure .* gpuProbes=(\d+)', run.log))):
        yield 'no GPU probe was measured'


def build_problems(candidate, baseline):
    """Every reason the ray-query runs of two builds cannot be compared, or an empty list."""
    builds = {'candidate': candidate, 'baseline': baseline}
    found = [f'{name} {problem}' for name, runs in builds.items() for problem in problems(runs)]
    new, old = ([run for run in runs if run.mode == 'on'] for runs in builds.values())
    found += [f'{name} {run.name}: {problem}' for name, runs in (('candidate', new), ('baseline', old))
              for run in runs for problem in build_run_problems(run)]
    if len(new) != len(old):
        found.append(f'both builds need the same number of ray-query runs, found {len(new)} and {len(old)}')
    if found:
        return found
    if new[0].result['runtime_sha256'][LAYER] == old[0].result['runtime_sha256'][LAYER]:
        return ['both folders hold runs of the same build']
    if solves_whole_probes(old[0]) and not solves_whole_probes(new[0]):
        return ['the candidate has the older log format, so the two folders look swapped']
    for first, second in zip(new, old):
        names = f'candidate {first.name} and baseline {second.name}'
        expected = build_identity(second)
        found += [f'{names}: {key} differs' for key, value in build_identity(first).items() if value != expected[key]]
        seconds = route_seconds(first), route_seconds(second)
        if abs(seconds[0] - seconds[1]) > ROUTE_TOLERANCE * seconds[1]:
            found.append(f'{names}: the route took {seconds[0]:.1f} seconds and {seconds[1]:.1f}')
    return found


def verdict(ray, cpu):
    """Call a difference real only when the two ranges do not overlap and the medians are at least 2% apart."""
    if abs(median(ray) - median(cpu)) < SMALLEST_DIFFERENCE * median(cpu):
        return 'no clear difference'
    if max(ray) < min(cpu):
        return 'faster'
    return 'slower' if min(ray) > max(cpu) else 'no clear difference'


def supports_automatic(rows):
    return (rows['complete lighting median ms']['verdict'] == 'faster' and
            not any(row['verdict'] == 'slower' for name, row in rows.items() if 'lighting' in name or 'frame' in name))


def build_accepted(rows):
    return (rows['complete lighting median ms']['verdict'] == 'faster' and
            not any(rows[name]['verdict'] == 'slower' for name in BUILD_VERDICTS))


def day_seconds(clock):
    hours, minutes, seconds = clock.split(':')
    return int(hours) * 3600 + int(minutes) * 60 + float(seconds)


def walk_seconds(run):
    return (run.result['end']['tick_ns'] - run.result['start']['tick_ns']) / 1e9


def walk_log(run):
    """Every timed log line, and whether it was written during the walk. The clock may pass midnight."""
    start, length = day_seconds(run.result['start']['log_time']), walk_seconds(run)
    return [((day_seconds(line[:12]) - start) % 86400 <= length, line) for line in run.log.splitlines()
            if re.match(r'\d\d:\d\d:\d\d\.\d{3} ', line)]


def preparations(run):
    """Milliseconds the solver thread spent preparing each geometry revision of the walk.

    One revision can be prepared several times. Without all of its lines the sum would be too low, so a revision that
    was also prepared before or after the walk does not count.
    """
    spent, outside = {}, set()
    for walking, line in walk_log(run):
        if match := PREPARED.search(line):
            revision = int(match[1])
            if walking:
                spent[revision] = spent.get(revision, 0) + sum(float(ms) for ms in match.groups()[1:] if ms)
            else:
                outside.add(revision)
    return {revision: ms for revision, ms in spent.items() if revision not in outside}


def answered_revisions(run):
    """Geometry revisions that got GPU answers during the walk. None stands for a pass that does not name its revision."""
    found, waiting = set(), False
    for walking, line in walk_log(run):
        if batch := re.search(r'GIRAYBATCH .* supplied=(\d+)', line):
            if waiting:
                found.add(None)
            waiting = walking and int(batch[1]) > 0
        elif waiting and (replaced := re.search(r'LOCALPROBEGI measure .* geometryReplacements=(\d+)', line)):
            found.add(int(replaced[1]) + 1)
            waiting = False
    return found | ({None} if waiting else set())


def walk_problems(run):
    """What makes one walk unusable on its own."""
    manifest = run.result
    if manifest.get('status') != 'COMPLETE':
        yield f"the walk did not finish: {manifest.get('reason', 'no walk-manifest.json')}"
        return
    if not run.log:
        yield 'the layer log is missing or empty'
        return
    yield from settings_problems(run)
    if not manifest.get('build_id'):
        yield 'the build of the Vulkan layer was not recorded'
    if manifest.get('gi_ray_query') != 'on':
        yield 'the walk did not ask for ray query'
    yield from ray_query_problems(run)
    yield from fallback_problems(run)
    planned = manifest['route']['events']
    if len(manifest['events']) != len(planned):
        yield 'not every key of the route was sent'
    for event in manifest['events']:
        if abs(event['actual_seconds'] - event['seconds']) > WALK_SECONDS:
            yield f"{event['key']} {event['action']} came at {event['actual_seconds']:.2f} seconds instead of {event['seconds']:g}"
    if abs(walk_seconds(run) - planned[-1]['seconds']) > WALK_SECONDS:
        yield f"the walk took {walk_seconds(run):.2f} seconds instead of {planned[-1]['seconds']:g}"
    lines = [line for _, line in walk_log(run) if re.search(r'GIRAYINDEX revision=\d+ prepared ', line)]
    for line in lines:
        if not PREPARED.search(line):
            yield f'a preparation time is incomplete: {line[line.index("GIRAYINDEX"):]}'
    if not preparations(run):
        yield 'no geometry update was prepared during the walk'
    answered = answered_revisions(run)
    if None in answered:
        yield 'a pass with GPU results does not name its geometry revision'
    prepared = {int(match[1]) for line in lines if (match := PREPARED.search(line))}
    for revision in sorted(answered - {None} - prepared):
        yield f'revision {revision} got GPU results but its preparation was not logged'


def position_problems(first, second):
    """Where two walks of one route drifted apart."""
    rows = [walk.result['positions'] for walk in (first, second)]
    if [row['checkpoint'] for row in rows[0]] != [row['checkpoint'] for row in rows[1]]:
        yield 'the checkpoints differ'
        return
    for new, old in zip(*rows):
        yards = math.dist(new['position'], old['position'])
        if yards > WALK_YARDS:
            yield f"the positions at {new['checkpoint']} are {yards:.1f} yards apart"
        turn = abs(math.remainder(new['facing'] - old['facing'], math.tau))
        if turn > WALK_RADIANS:
            yield f"the facings at {new['checkpoint']} are {turn:.2f} radians apart"


def times_whole_preparation(run):
    return ' capture=' in run.log


def walk_build_problems(candidate, baseline):
    """Every reason the walks of two builds cannot be compared, or an empty list."""
    builds = {'candidate': candidate, 'baseline': baseline}
    found = [f'{name} {run.name}: {problem}' for name, runs in builds.items() for run in runs for problem in walk_problems(run)]
    if min(map(len, builds.values())) < MINIMUM_PER_MODE or len(candidate) != len(baseline):
        found.append(f'each build needs the same number of walks and at least {MINIMUM_PER_MODE}, '
                     f'found {len(candidate)} and {len(baseline)}')
    if found:
        return found
    for name, runs in builds.items():
        for run in runs[1:]:
            found += [f'{name} {run.name}: {key} differs from {runs[0].name}' for key in (*WALK_INPUTS, 'settings', 'runtime_sha256')
                      if run.result.get(key) != runs[0].result.get(key)]
    new, old = candidate[0], baseline[0]
    if new.result['build_id'] == old.result['build_id']:
        found.append('both folders hold walks of the same build')
    elif times_whole_preparation(old) and not times_whole_preparation(new):
        found.append('the candidate has the older log format, so the two folders look swapped')
    found += [f'candidate and baseline: {key} differs' for key in WALK_INPUTS if new.result.get(key) != old.result.get(key)]
    if build_settings(new) != build_settings(old):
        found.append('candidate and baseline: settings differs')
    return found + [f'candidate {first.name} and baseline {second.name}: {problem}' for first, second in zip(candidate, baseline)
                    for problem in position_problems(first, second)]


def load_walks(folder):
    """One walk per subfolder, in the order of the numbers in their names."""
    def order_key(path):
        return [int(part) if part.isdigit() else part for part in re.split(r'(\d+)', path.name)]

    walks = []
    for path in sorted((path for path in folder.iterdir() if path.is_dir()), key=order_key):
        manifest = next(path.glob('*/*/walk-manifest.json'), None)
        log = manifest and manifest.with_name('northlight.vulkan.log')
        walks.append(Run(path.name, 'on', json.loads(manifest.read_text(encoding='utf-8')) if manifest else {},
                         log.read_text(encoding='utf-8', errors='replace') if log and log.is_file() else '', ''))
    return walks


def load(folder):
    runs = []
    for path in sorted(folder.glob('[0-9]*-o*'), key=lambda path: int(path.name.split('-')[0])):
        source = path / RESULT
        text = {name: (source / name).read_text(encoding='utf-8', errors='replace') if (source / name).is_file() else ''
                for name in ('result.json', 'northlight.vulkan.log', 'server.log')}
        runs.append(Run(path.name, path.name.split('-')[1], json.loads(text['result.json'] or '{}'),
                        text['northlight.vulkan.log'], text['server.log']))
    return runs


def print_problems(found):
    print('FAIL: the runs do not match, so they are not compared')
    for problem in found:
        print(f'  {problem}')


def cells(*columns):
    return ''.join(f'{f"{median(values):.3f} ({min(values):.3f}-{max(values):.3f})":>26}' for values in columns)


def compare(folder):
    runs = load(folder)
    report = {'runs': [run.name for run in runs], 'problems': problems(runs)}
    if report['problems']:
        print_problems(report['problems'])
    else:
        rows = report['metrics'] = {}
        print(f'PASS: {len(runs)} matched runs')
        print(f'{"":30}{"ray query":>26}{"CPU":>26}  ray query is')
        for name, measure in METRICS.items():
            ray, cpu = ([measure(run) for run in runs if run.mode == mode] for mode in ('on', 'off'))
            rows[name] = {'ray_query': ray, 'cpu': cpu, 'verdict': verdict(ray, cpu)}
            print(f'{name:30}{cells(ray, cpu)}  {rows[name]["verdict"]}')
        report['supports_automatic'] = supports_automatic(rows)
        print('These runs support automatic ray queries on this GPU and route' if report['supports_automatic'] else
              'These runs do not support automatic ray queries: keep them opt-in')
    (folder / 'comparison.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return int(bool(report['problems']))


def compare_builds(folder, baseline):
    builds = {'candidate': load(folder), 'baseline': load(baseline)}
    report = {name: [run.name for run in runs if run.mode == 'on'] for name, runs in builds.items()}
    report['problems'] = build_problems(*builds.values())
    report['accepted'] = False
    if report['problems']:
        print_problems(report['problems'])
    else:
        rows = report['metrics'] = {}
        print(f'PASS: {len(report["candidate"])} matched ray-query runs per build')
        print(f'{"":30}{"candidate":>26}{"baseline":>26}  candidate is')
        for name in (*BUILD_VERDICTS, *(name for name in METRICS if name not in BUILD_VERDICTS)):
            new, old = ([METRICS[name](run) for run in runs if run.mode == 'on'] for runs in builds.values())
            rows[name] = {'candidate': new, 'baseline': old}
            if name in BUILD_VERDICTS:
                rows[name]['verdict'] = verdict(new, old)
            print(f'{name:30}{cells(new, old)}  {rows[name].get("verdict", "(not judged)")}')
        report['accepted'] = build_accepted(rows)
        print('PASS: complete lighting is faster and no frame time is slower' if report['accepted'] else
              'FAIL: the candidate needs faster complete lighting and no slower frame time')
    (folder / 'baseline-comparison.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return int(not report['accepted'])


def distribution(samples):
    ordered = sorted(samples)
    return {'updates': len(ordered), 'median_ms': median(ordered), 'p90_ms': percentile(ordered, .9),
            'min_ms': ordered[0], 'max_ms': ordered[-1]}


def compare_walks(folder, baseline):
    builds = {'candidate': load_walks(folder), 'baseline': load_walks(baseline)}
    report = {name: [run.name for run in runs] for name, runs in builds.items()}
    report['problems'] = walk_build_problems(*builds.values())
    report['accepted'] = False
    if report['problems']:
        print_problems(report['problems'])
    else:
        print(f'PASS: {len(report["candidate"])} matched walks per build')
        print('Preparation on the solver thread per geometry update, without GPU time')
        print(f'{"":30}{"updates":>9}{"median ms":>11}{"p90 ms":>11}{"min ms":>11}{"max ms":>11}')
        report['walks'], report['total'] = {}, {}

        def show(name, row):
            print(f'{name:30}{row["updates"]:>9}' + ''.join(f'{row[key]:>11.3f}' for key in ('median_ms', 'p90_ms', 'min_ms', 'max_ms')))

        samples = {name: [preparations(run) for run in runs] for name, runs in builds.items()}
        for index in range(len(report['candidate'])):
            for name, runs in builds.items():
                spent = samples[name][index]
                row = {'walk': runs[index].name, **distribution(spent.values()), 'revisions': spent}
                report['walks'].setdefault(name, []).append(row)
                show(f'{name} {runs[index].name}', row)
        for name, walks in samples.items():
            report['total'][name] = distribution([ms for walk in walks for ms in walk.values()])
            show(f'{name}, all walks', report['total'][name])
        if times_whole_preparation(builds['candidate'][0]) and not times_whole_preparation(builds['baseline'][0]):
            report['note'] = ('The baseline does not log the time it takes to record its build commands, '
                              'so this comparison slightly favours the baseline')
            print(report['note'])
        report['accepted'] = report['total']['candidate']['median_ms'] < report['total']['baseline']['median_ms']
        print('PASS: the candidate has the lower median preparation time' if report['accepted'] else
              'FAIL: the candidate needs a lower median preparation time')
    (folder / 'walk-comparison.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return int(not report['accepted'])


def measure(args):
    args.output.mkdir(parents=True)
    modes = order(args.pairs)
    for index, mode in enumerate(modes, 1):
        print(f'Run {index} of {len(modes)}: {MODES[mode]}', flush=True)
        command = [sys.executable, str(SCRIPTS / 'benchmark_gameplay.py'), '--case', 'x64-vklayer', '--scene', 'stress-route',
                   '--effects', '1', '--gi-ray-query', mode, '--no-capture-frame', '--client', str(args.client),
                   '--runtime', str(args.runtime), '--resolution', args.resolution, '--output', str(args.output / f'{index}-{mode}')]
        if args.private_adapter_probe:
            command += ['--private-adapter-probe', str(args.private_adapter_probe)]
        if subprocess.run(command).returncode:
            raise SystemExit(f'Run {index} failed, so the remaining runs were skipped')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='New folder for the runs, on the same drive as the client')
    parser.add_argument('--compare-only', action='store_true', help='Compare the runs already saved in the folder')
    parser.add_argument('--baseline', type=Path, metavar='FOLDER',
                        help='With --compare-only or --walk-compare: compare with the runs of another build saved in FOLDER')
    parser.add_argument('--walk-compare', action='store_true',
                        help='With --baseline: compare the preparation time of walks saved by benchmark_gameplay.py --walk-route, '
                             'one subfolder per walk, paired in the order of their numbers')
    parser.add_argument('--pairs', type=int, default=MINIMUM_PER_MODE, help='Ray-query and CPU pairs, about 6 minutes each (default: 3)')
    parser.add_argument('--client', type=Path, default=os.environ.get('NORTHLIGHT_CLIENT'), help='Client folder (default: NORTHLIGHT_CLIENT)')
    parser.add_argument('--runtime', type=Path, help='Unpacked Vulkan layer package')
    parser.add_argument('--private-adapter-probe', type=Path, help='x64 DXVK d3d9.dll for clients that find no display on the hidden desktop')
    parser.add_argument('--resolution', default='1920x1080')
    args = parser.parse_args()
    if args.walk_compare and (args.compare_only or not args.baseline):
        parser.error('--walk-compare needs --baseline and replaces --compare-only')
    if args.baseline:
        if not args.compare_only and not args.walk_compare:
            parser.error('--baseline needs --compare-only or --walk-compare')
        for folder in (args.output, args.baseline):
            if not folder.is_dir():
                parser.error(f'{folder} is not a folder with saved runs')
        return (compare_walks if args.walk_compare else compare_builds)(args.output, args.baseline)
    if not args.compare_only:
        if args.pairs < MINIMUM_PER_MODE:
            parser.error(f'--pairs must be at least {MINIMUM_PER_MODE} to show the variation between runs')
        if not args.client or not args.runtime:
            parser.error('Measuring needs --client and --runtime')
        if args.output.exists():
            parser.error('The output folder already exists. Use --compare-only to compare its runs')
        measure(args)
    return compare(args.output)


if __name__ == '__main__':
    raise SystemExit(main())
