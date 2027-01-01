"""Run both CPU height ownership checks once per runner invocation."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def source_hashes():
    watched = [*fp.SRC.rglob('*.h'), *fp.SRC.rglob('*.inl'), Path(__file__),
               fp.TESTS / 'test_height_gpu_ownership.py', fp.TESTS / 'height_gpu_ownership.cpp',
               fp.TESTS / 'displacement_subdivision.cpp', fp.TESTS / 'displacement_state_reuse.cpp']
    return {str(path): sha(path) for path in watched}


def build_cpu(out, inputs):
    prefix = (fp.TESTS / 'displacement_state_reuse.cpp').read_text(encoding='utf-8').split('struct DisplacementStateTestAccess {')[0]
    (out / 'height_ownership_fixture.h').write_text(prefix, encoding='utf-8')
    def run_mode(mode):
        exe = out / f'height-{mode}.exe'
        fp.build_fixture([
            str(fp.zig()), 'c++', '-target', fp.zig_target(), '-' + mode, '-UNDEBUG', '-std=c++17',
            '-Wno-microsoft-exception-spec', '-I', str(out), *fp.test_include_flags(),
            str(fp.TESTS / 'height_gpu_ownership.cpp'), '-luser32', '-luuid', '-o', str(exe),
        ], log=out / f'{mode}-build.log', timeout=300)
        result = subprocess.run([str(exe)], text=True, capture_output=True, timeout=120)
        (out / f'{mode}.log').write_text(result.stdout + result.stderr, encoding='utf-8')
        result.check_returncode()
        assert 'HEIGHT_OWNERSHIP_PASS' in result.stdout, mode
        return {'mode': mode, 'output': result.stdout}
    with ThreadPoolExecutor(max_workers=2) as pool:
        runs = list(pool.map(run_mode, ('O2', 'O0')))
    for r in runs:
        print(r['output'], flush=True)
    assert inputs == source_hashes(), 'Inputs changed during CPU checks'
    return runs


def prepare_cpu(out):
    inputs = source_hashes()
    optimized = out / 'height-O2.exe'
    shared = os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD')
    if not shared:
        return inputs, build_cpu(out, inputs), optimized
    directory = Path(shared)
    receipt = json.loads((directory / 'cpu.json').read_text(encoding='utf-8'))
    assert receipt['inputs'] == inputs and receipt['target'] == fp.zig_target(), 'CPU inputs changed'
    runs = receipt['runs']
    assert [r['mode'] for r in runs] == ['O2', 'O0']
    for run in runs:
        assert 'HEIGHT_OWNERSHIP_PASS' in run['output']
        print(run['output'], flush=True)
    shutil.copy2(directory / optimized.name, optimized)
    assert sha(optimized) == receipt['sha256'], 'Optimized height fixture changed'
    return inputs, runs, optimized


if __name__ == '__main__':
    out = fp.output_dir()
    out.mkdir(parents=True, exist_ok=True)
    inputs = source_hashes()
    runs = build_cpu(out, inputs)
    (out / 'cpu.json').write_text(json.dumps(dict(inputs=inputs, runs=runs, target=fp.zig_target(),
                                                sha256=sha(out / 'height-O2.exe'))), encoding='utf-8')
