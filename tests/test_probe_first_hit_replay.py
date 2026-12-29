# northlight-test: requires=zig,windows-exe,client timing slow
"""Best possible completion gain from ready-made static GI first hits, on real world-cache geometry.

Probe results must match the CPU pass exactly. Timings are reported, not asserted.
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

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

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--runs', type=int, default=7)
parser.add_argument('--rays', type=int, default=48)
parser.add_argument('--bounces', type=int, default=3)
parser.add_argument('--threads', type=int, nargs='+', default=[1, 4])
args = parser.parse_args()

cache = fp.world_cache()
out = fp.output_dir()/'probe-first-hit-replay'
out.mkdir(parents=True, exist_ok=True)

source = fp.src('world_gi.cpp').read_text()
trace = 'h=bvh.trace(position,direction,.0005f,l.maxDistance);'
assert source.count(trace) == 2, 'preflight first-hit search moved'
copy = out/'world_gi.cpp'
copy.write_text('#include "probe_first_hit_replay_hook.h"\n' +
                source.replace(trace, 'h=northlightReplayFirstHit(bvh,position,direction,i,l.maxDistance);'))
exe = out/'replay.exe'
command = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', *fp.test_include_flags(),
           str(Path(__file__).with_suffix('.cpp')), str(copy), '-o', str(exe)]
built = subprocess.run(command, env=fp.zig_env(), capture_output=True, text=True)
(out/'compile.log').write_text(built.stdout+built.stderr)
assert built.returncode == 0, built.stderr[-4000:]

report = []
for threads in args.threads:
    for name, map_name, position, step in WORKLOADS:
        run = [str(exe), str(cache), str(args.runs), str(args.rays), str(args.bounces), str(threads),
               name, map_name, *map(str, position), str(step)]
        result = subprocess.run(run, capture_output=True, text=True, timeout=1200)
        print(result.stdout+result.stderr, end='', flush=True)
        assert result.returncode == 0, f'{name} threads={threads} failed'
        report.append(result.stdout)
(out/'report.txt').write_text(''.join(report))
(out/'validation.json').write_text(json.dumps(dict(pass_=True, runs=args.runs, rays=args.rays,
    bounces=args.bounces, threads=args.threads), indent=2)+'\n')
print('PROBE_FIRST_HIT_REPLAY_PASS: replayed probes match the CPU pass exactly')
