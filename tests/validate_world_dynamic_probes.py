#!/usr/bin/env python3
# northlight-test: requires=zig
"""Native deterministic transport/cache regression; never starts a game."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def main():
    sources = ['world_dynamic_probes.h', 'moving_probe_group.h', 'gi_solve_pool.h', 'world_probe_progress.h',
               'test_world_dynamic_probes.cpp', 'test_world_moving_replay.cpp',
               'world_probe_cache.h', 'world_gi.h', 'world_gi.cpp']
    architectures = ('x86', 'x86_64') if os.name == 'nt' else ('native',)
    sanitizers = [] if os.name == 'nt' else ['address', 'undefined']
    output_lines = []
    with tempfile.TemporaryDirectory(prefix='northlight-dynamic-probes-') as tmp:
        for arch in architectures:
            if os.name == 'nt':
                compiler = [str(fp.zig()), 'c++', '-target', f'{arch}-windows-gnu']
                flags = ['-std=c++17', '-O2', '-UNDEBUG']
                replay_extra = []
                env = fp.zig_env()
                ext = f'-{arch}.exe'
            else:
                compiler = ['clang++']
                flags = ['-std=c++17', '-O1', '-g', '-fsanitize=address,undefined']
                replay_extra = ['-pthread']
                env = None
                ext = ''
            binary = Path(tmp) / f'test{ext}'
            subprocess.run([*compiler, *flags, *fp.test_include_flags(),
                            str(HERE / 'test_world_dynamic_probes.cpp'),
                            str(fp.src('world_gi.cpp')), '-o', str(binary)], env=env, check=True)
            res1 = subprocess.run([str(binary)], check=True, capture_output=True, text=True)
            replay = Path(tmp) / f'replay{ext}'
            subprocess.run([*compiler, *flags, *replay_extra, *fp.test_include_flags(),
                            str(HERE / 'test_world_moving_replay.cpp'),
                            str(fp.src('world_gi.cpp')), '-o', str(replay)], env=env, check=True)
            res2 = subprocess.run([str(replay)], check=True, capture_output=True, text=True)
            output_lines.extend(res1.stdout.splitlines())
            output_lines.extend(res2.stdout.splitlines())
    report = {
        'result': 'passed', 'runtime_game_test': False,
        'reproduce': 'python3 tests/validate_world_dynamic_probes.py',
        'architectures': list(architectures),
        'sanitizers': sanitizers, 'output': output_lines,
        'limits': {
            'dynamic_probes_per_publication': 512,
            'dynamic_solves_per_publication': 128,
            'correction_reuse': 'Valid while the anchored (0.5-unit hysteresis, one-unit quantized) bounds of actors within 48 units are unchanged; budget spent nearest tier 32 then oldest first; a mismatched correction is applied at most 8 captures; unused entries retained 16 captures.',
            'full_dynamic_influence_distance_from_draw_bounds': 12,
            'zero_dynamic_influence_distance_from_draw_bounds': 24,
            'actor_capture': 'Visible submitted geometry only; offscreen actors are not inferred.',
            'dynamic_path_replay': 'Static-only ray paths recorded once per probe and static generation (4 MiB budget); a re-solve replays their moving queries any-hit and retraces only touched rays. Bit-identical to the direct moving solve.',
            'dynamic_visibility': 'Static validity and distance moments retained; moving geometry changes radiance only.',
            'static_generation': 'Map/geometry/lighting changes still invalidate the static cache.'
        },
        'sha256': {name: hashlib.sha256(fp.tracked(name).read_bytes()).hexdigest() for name in sources}
    }
    (fp.output_dir() / 'world-dynamic-probes-validation.json').write_text(json.dumps(report, indent=2) + '\n')
    print('\n'.join(output_lines))


if __name__ == '__main__':
    main()
