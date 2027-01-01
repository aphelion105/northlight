#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan,ray-query,world-cache,world-cache-kalimdor,world-cache-northrend timing prebuild slow
"""Direct GPU probe solves, calibration, and held-out tolerance acceptance."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO/'scripts'))
import build_vulkan_layer as layer  # noqa: E402
import vk_validation  # noqa: E402

# name, map, position, step: 0 is a cold window, else the yards moved from an already solved one.
WORKLOADS = [
    ('stormwind-cold', 'Azeroth', (-8833, 626, 94), 0),
    ('goldshire-cold', 'Azeroth', (-9464, 62, 56), 0),
    ('darkshire-cold', 'Azeroth', (-10560, -1170, 28), 0),
    ('orgrimmar-cold', 'Kalimdor', (1629, -4373, 31), 0),
    ('dalaran-cold', 'Northrend', (5804, 624, 648), 0),
    ('stormwind-step', 'Azeroth', (-8833, 626, 94), 16),
    ('goldshire-step', 'Azeroth', (-9464, 62, 56), 16),
]

CALIBRATION_WORLD = [
    ('stormwind-cal', 'Azeroth', (-8833, 626, 94), ('opaque_untextured', 'textured', 'cutout')),
    ('stormwind-keep-cal', 'Azeroth', (-8455, 349.5, 124), ('textured', 'cutout')),
    ('goldshire-cal', 'Azeroth', (-9464, 62, 56), ('opaque_untextured', 'textured', 'cutout')),
    ('darkshire-cal', 'Azeroth', (-10560, -1170, 28), ('opaque_untextured', 'textured', 'cutout')),
]

ACCEPTANCE_WORLD = [
    ('dalaran-acc-v3', 'Northrend', (5785, 670, 648), 40),
    ('orgrimmar-acc-v3', 'Kalimdor', (1610, -4380, 22), 0),
    ('ratchet-acc-v3', 'Kalimdor', (-945, -3795, 14), 0),
    ('felwood-forest-acc-v3', 'Kalimdor', (5165, -245, 258), 0),
]

# An actor walks through these, above the detail and coarse layers.
DOWNSTREAM_WORLD = [
    ('dalaran-down', 'Northrend', (5804, 624, 648)),
    ('ratchet-down', 'Kalimdor', (-945, -3795, 14)),
    ('felwood-down', 'Kalimdor', (5165, -245, 258)),
]
# Both solvers on the same simplified surfaces. Keep the second list to places no other check uses.
NEAR_EXACT_CALIBRATION = [(f'{name}-near', map_name, position) for name, map_name, position, _ in CALIBRATION_WORLD]
NEAR_EXACT_WORLD = [
    ('ironforge-near', 'Azeroth', (-4918, -941, 501)),
    ('booty-bay-near', 'Azeroth', (-14297, 530, 9)),
    ('astranaar-near', 'Kalimdor', (2745, -378, 108)),
    ('amberpine-near', 'Northrend', (3426, -2780, 202)),
]
DOWNSTREAM_METRICS = ('corrected_sh', 'patch_sh', 'seam_sh', 'detail_gap_sh', 'coarse_gap_sh')
RELATIVE_PATCH_LIMIT = .01  # of the GPU probe's light, within 12 yards of the actor

REQUIRED_CLASSES = ('opaque_untextured', 'textured', 'cutout', 'high_contrast')
METRIC_NAMES = (
    'fixed_sh', 'source_sun_sh', 'source_sky_sh', 'source_secondary_sh',
    'relit_sh', 'aurora_sector_sh', 'moment1_norm', 'moment2_norm',
)
TOLERANCES_PATH = Path(__file__).resolve().parent / 'probe_gi_tolerances.json'

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--runs', type=int, default=9)
parser.add_argument('--rays', type=int, default=48)
parser.add_argument('--bounces', type=int, default=3)
parser.add_argument('--calibrate', action='store_true',
                    help='Run disjoint calibration scenes only and print calibration summary')
args = parser.parse_args()

out = fp.output_dir()/'probe-solve-gpu'
generated = out/'generated'
generated.mkdir(parents=True, exist_ok=True)
layer.compile_gpu_probe_solve(layer.glslang(None), generated)
exe = out/'probe-solve-gpu.exe'
# Instrument the CPU entry points in this fixture only. Leave tracePlane alone.
source = fp.src('world_gi.cpp').read_text(encoding='utf-8')
for signature in ('RayHit BVH::trace(', 'bool BVH::occluded('):
    assert source.count(signature) == 1
    start = source.index('{', source.index(signature)) + 1
    source = source[:start] + '++transportCalls;' + source[start:]
instrumented = generated/'probe_solve_reference.cpp'
instrumented.write_text('#include <atomic>\nstd::atomic<unsigned> transportCalls{};\n' + source, encoding='utf-8')
command = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', *fp.test_include_flags(),
           '-I', str(fp.SRC/'vklayer'), '-I', str(generated), '-I', str(layer.headers(None)),
           str(Path(__file__).with_suffix('.cpp')), str(instrumented), '-o', str(exe)]
fp.build_fixture(command, env=fp.zig_env(), log=out/'compile.log')
fp.build_only_done()

env = {k: v for k, v in os.environ.items() if k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'   # overlays and ReShade stay out
if not os.environ.get(vk_validation.KNOB):
    os.environ[vk_validation.KNOB] = str((out/'validation').resolve())
logs = []


def run(*arguments):
    result = subprocess.run([str(exe), *map(str, arguments)], env=vk_validation.from_knob(dict(env), logs=logs),
                            capture_output=True, text=True, timeout=1800)
    # Keep the full input lists in the JSON report without flooding test logs.
    for line in result.stdout.splitlines():
        if line.startswith(('PARITY_RESULT ', 'REPEATABILITY_RESULT ')) and ',"model_hashes":' in line:
            line = line.split(',"model_hashes":', 1)[0] + '}'
        print(line)
    print(result.stderr, end='', flush=True)
    return result


def parse_tagged(stdout, tag):
    rows = []
    prefix = tag + ' '
    for line in stdout.splitlines():
        if line.startswith(prefix):
            row = json.loads(line[len(prefix):])
            if args.calibrate and tag in ('PARITY_RESULT', 'REPEATABILITY_RESULT'):
                identities = row.get('model_hashes', [])
                assert len(identities) == row['models'] and all(identities), f"{row['dataset']}: missing model identities"
                assert len(row.get('seeds', [])) == row['total'], f"{row['dataset']}: missing probe seeds"
                for metric in row['metrics'].values():
                    if metric['max'] > 0:
                        assert row['seeds'][metric['worst_index']] == metric['worst_seed'], row['dataset']
            rows.append(row)
    return rows


def round_up_2sig(value, floor_val):
    v = max(float(value), float(floor_val))
    if v <= 0.0:
        return float(floor_val)
    exp = math.floor(math.log10(v)) - 1
    scale = 10.0 ** exp
    return float(f'{math.ceil(v / scale) * scale:.2g}')


cache = fp.world_cache(required=False)

if args.calibrate:
    assert cache, 'Calibration requires the world cache'
    cal_rows = []
    rep_rows = []
    report = []
    for name, map_name, position, variants in CALIBRATION_WORLD:
        for variant in variants:
            suffix = 'opaque' if variant == 'opaque_untextured' else variant
            ds = f'{name}-{suffix}'
            result = run('calibrate-world', cache, args.rays, args.bounces, ds, map_name, *position, variant)
            assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{ds} failed ({result.returncode})'
            report.append(result.stdout)
            cal_rows.extend(parse_tagged(result.stdout, 'PARITY_RESULT'))
            rep_rows.extend(parse_tagged(result.stdout, 'REPEATABILITY_RESULT'))
    result = run('calibrate-high-contrast', args.rays, args.bounces)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'cal-high-contrast failed ({result.returncode})'
    report.append(result.stdout)
    cal_rows.extend(parse_tagged(result.stdout, 'PARITY_RESULT'))
    assert len(logs) == len(report)
    vk_validation.check_logs(logs)

    summary = {'calibration_rows': cal_rows, 'repeatability_rows': rep_rows}
    (out/'calibration_summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    print(f'CALIBRATION_DONE rows={len(cal_rows)} summary={out / "calibration_summary.json"}')
    sys.exit(0)

# Acceptance mode: require frozen tolerances before running any held-out comparison.
assert TOLERANCES_PATH.is_file(), f'Frozen tolerances missing: {TOLERANCES_PATH}'
tolerances = json.loads(TOLERANCES_PATH.read_text(encoding='utf-8'))
class_limits = tolerances.get('classes', {})
for cls in REQUIRED_CLASSES:
    assert cls in class_limits, f'Missing tolerance class: {cls}'

near_exact = tolerances['near_exact']


def near_exact_failures(rows):
    for row in rows:
        assert (row['light_limit'], row['moment_limit']) == (near_exact['different_relative_light'], near_exact['different_moment1_norm'])
    return [f"{row['dataset']} ({row['class']}) {metric}={row[metric]} > {near_exact[limit]} (worst={row['worst_pos']})"
            for row in rows for metric, limit in (('different_fraction', 'different_fraction'), ('median', 'median_relative_light'),
                                                  ('validity_mismatch_fraction', 'validity_mismatch_fraction'))
            if not float(row[metric]) <= float(near_exact[limit])]


report = []
result = run('synthetic')
assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'synthetic scenes failed ({result.returncode})'
report.append(result.stdout)

result = run('queue')
assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'queue lifetime failed ({result.returncode})'
report.append(result.stdout)

for name, map_name, position, step in WORKLOADS if cache else []:
    result = run('workload', cache, args.runs, args.rays, args.bounces, name, map_name, *position, step)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{name} failed ({result.returncode})'
    report.append(result.stdout)
assert cache, 'Recorded probe workloads require the world cache'

near_exact_rows = []
for arguments in [('calibrate-high-contrast', args.rays, args.bounces),
                  *[('near-exact-world', cache, args.rays, args.bounces, name, map_name, *position, 0) for name, map_name, position in NEAR_EXACT_CALIBRATION]]:
    result = run(*arguments)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{arguments} failed ({result.returncode})'
    report.append(result.stdout)
    near_exact_rows.extend(parse_tagged(result.stdout, 'NEAR_EXACT_RESULT'))
# stop here on a miss, before looking at the held-out places
missed = near_exact_failures(near_exact_rows)
assert not missed, 'Near-exact calibration failures:\n' + '\n'.join(missed)

for name, map_name, position in NEAR_EXACT_WORLD:
    result = run('near-exact-world', cache, args.rays, args.bounces, name, map_name, *position, 0)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{name} failed ({result.returncode})'
    report.append(result.stdout)
    near_exact_rows.extend(parse_tagged(result.stdout, 'NEAR_EXACT_RESULT'))

parity_rows = []
result = run('accept-synthetic', args.rays, args.bounces)
assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'accept-synthetic failed ({result.returncode})'
report.append(result.stdout)
parity_rows.extend(parse_tagged(result.stdout, 'PARITY_RESULT'))
near_exact_rows.extend(parse_tagged(result.stdout, 'NEAR_EXACT_RESULT'))

for name, map_name, position, step in ACCEPTANCE_WORLD:
    result = run('accept-world', cache, args.rays, args.bounces, name, map_name, *position, step)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{name} failed ({result.returncode})'
    report.append(result.stdout)
    parity_rows.extend(parse_tagged(result.stdout, 'PARITY_RESULT'))

downstream_rows = []
stability_rows = []
for arguments in [('downstream-synthetic', args.rays, args.bounces),
                  *[('downstream-world', cache, args.rays, args.bounces, name, map_name, *position, 0) for name, map_name, position in DOWNSTREAM_WORLD]]:
    result = run(*arguments)
    assert result.returncode == 0 and 'PROBE_SOLVE_GPU_DONE' in result.stdout, f'{arguments} failed ({result.returncode})'
    report.append(result.stdout)
    parity_rows.extend(parse_tagged(result.stdout, 'PARITY_RESULT'))
    near_exact_rows.extend(parse_tagged(result.stdout, 'NEAR_EXACT_RESULT'))
    downstream_rows.extend(parse_tagged(result.stdout, 'DOWNSTREAM_RESULT'))
    stability_rows.extend(parse_tagged(result.stdout, 'STABILITY_RESULT'))

assert len(logs) == len(report)
vk_validation.check_logs(logs)

seen_classes = set()
failures = near_exact_failures(near_exact_rows)
assert {row['class'] for row in near_exact_rows} == set(REQUIRED_CLASSES) - {'opaque_untextured'}, 'a kind of surface has no near-exact check'
for row in parity_rows:
    ds = row['dataset']
    cls = row['class']
    assert cls in class_limits, f'{ds}: unknown class {cls}'
    seen_classes.add(cls)
    assert row['total'] > 0 and row['joint_valid'] > 0, f'{ds}: empty comparison'
    limits = class_limits[cls]
    vmf = float(row['validity_mismatch_fraction'])
    assert math.isfinite(vmf), f'{ds}: nonfinite validity_mismatch_fraction'
    if vmf > float(limits['validity_mismatch_fraction']):
        failures.append(f"{ds} ({cls}) validity_mismatch_fraction={vmf:.6g} > {limits['validity_mismatch_fraction']}")
    for metric in METRIC_NAMES:
        m = row['metrics'][metric]
        p95, mx = float(m['p95']), float(m['max'])
        assert math.isfinite(p95) and math.isfinite(mx), f'{ds}: nonfinite {metric}'
        lim = limits[metric]
        if p95 > float(lim['p95']):
            failures.append(f"{ds} ({cls}) {metric}.p95={p95:.6g} > {lim['p95']} (worst={m['worst_pos']} seed={m['worst_seed']})")
        if mx > float(lim['max']):
            failures.append(f"{ds} ({cls}) {metric}.max={mx:.6g} > {lim['max']} (worst={m['worst_pos']} seed={m['worst_seed']})")

assert {row['class'] for row in downstream_rows} == set(REQUIRED_CLASSES), 'a kind of surface never had an actor on it'
assert len(downstream_rows) == len(REQUIRED_CLASSES) + len(DOWNSTREAM_WORLD)
for row in downstream_rows:
    limit = class_limits[row['class']]['relit_sh']
    for percentile, value in zip(('p5', 'median', 'p95'), row['relative_patch'], strict=True):
        if not abs(float(value)) <= RELATIVE_PATCH_LIMIT:
            failures.append(f"{row['dataset']} ({row['class']}) relative_patch.{percentile}={value} outside +-{RELATIVE_PATCH_LIMIT}")
    for metric in DOWNSTREAM_METRICS:
        found = row['metrics'][metric]
        # The detail and coarse layers share too few positions with the static grid for a percentile.
        for bound in ('max',) if 'gap' in metric else ('p95', 'max'):
            if not float(found[bound]) <= float(limit[bound]):
                failures.append(f"{row['dataset']} ({row['class']}) {metric}.{bound}={found[bound]:.6g} > {limit[bound]} (worst={found['worst_pos']})")

assert [row['dataset'] for row in stability_rows] == ['down-opaque']
for row in stability_rows:
    limit = float(class_limits['opaque_untextured']['fixed_sh']['max'])
    assert row['solves'] == 12 * row['probes'] > 0, 'a nudged probe was left out'
    if not float(row['fixed_sh']['max']) <= limit:
        failures.append(f"{row['dataset']} nudged fixed_sh.max={row['fixed_sh']['max']:.6g} > {limit} (worst={row['fixed_sh']['worst_pos']})")

missing_classes = set(REQUIRED_CLASSES) - seen_classes
assert not missing_classes, f'Missing acceptance classes: {sorted(missing_classes)}'
assert not failures, 'Acceptance tolerance failures:\n' + '\n'.join(failures)

(out/'report.txt').write_text(''.join(report), encoding='utf-8')
(out/'acceptance_parity.json').write_text(json.dumps(parity_rows, indent=2) + '\n', encoding='utf-8')
(out/'validation.json').write_text(json.dumps(dict(pass_=True, runs=args.runs, rays=args.rays, bounces=args.bounces,
                                                   workloads=bool(cache), parity_datasets=len(parity_rows)), indent=2)+'\n')
print(f'PROBE_SOLVE_GPU_PASS: exact checks, GPU completions, memory budget and {len(parity_rows)} held-out parity datasets passed')
