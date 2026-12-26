"""ABBA timing of x86 D3D9 CPU stages on a hidden device. No frame or GPU timing."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp
from windows_gpu_guard import processes


def build(folder, source, reference):
    folder.mkdir()
    flags = []
    hashes = {}
    # Isolate all changed headers and their adjacent quoted includes.
    for name in ('world_probe_atlas.h', 'probe_texture_upload.h', 'probe_atlas_delta.h',
                 'probe_atlas_patch.h', 'world_update_profile.h', 'hdr_frame.h',
                 'weather_lens.h', 'local_light_batches.h', 'point_light_shadow.h',
                 'replay_bounds.h', 'replay_skin_envelope.inl'):
        path = fp.src(name)
        data = (subprocess.check_output(['git', 'cat-file', 'blob',
                 reference + ':' + path.relative_to(ROOT).as_posix()], cwd=ROOT)
                if reference else path.read_bytes())
        if name == 'world_update_profile.h' and b'volumeSeed(' not in data:
            flags.append('-DNORTHLIGHT_BENCH_SCALAR_KEY')
        if name == 'local_light_batches.h' and b'projectedBatches(' in data:
            flags.append('-DNORTHLIGHT_BENCH_PROJECTED')
        (folder/name).write_bytes(data)
        hashes[name] = hashlib.sha256(data).hexdigest()
    exe = folder/'stages.exe'
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++23',
                    '-O2', '-UNDEBUG', *flags, '-I', str(folder), *fp.test_include_flags(),
                    str(source), str(fp.src('world_gi.cpp')), '-luser32', '-o', str(exe)],
                   env=fp.zig_env(), check=True)
    return exe, hashes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference', required=True, help='Baseline commit for the isolated CPU headers')
    parser.add_argument('--backend', type=Path, action='append', help='x86 D3D9 DLL, defaults to system D3D9')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    processes()
    ref = subprocess.check_output(['git', 'rev-parse', '--verify', args.reference+'^{commit}'],
                                  cwd=ROOT, text=True).strip()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    support = (fp.TESTS/'shadow_transition_gpu.cpp').read_text().split('int main(int argc,')[0]
    source = out/'fixture.cpp'
    source.write_text('#include <chrono>\n'+support+(fp.TESTS/'x86_effect_stages.cpp').read_text())
    report = dict(reference=ref, headers={}, unit='CPU microseconds per call', backends=[])
    binaries = {}
    for mode in ('before', 'after'):
        binaries[mode], report['headers'][mode] = build(out/mode, source, ref if mode == 'before' else None)
    for backend in args.backend or [Path(os.environ['WINDIR'])/'SysWOW64/d3d9.dll']:
        runs = []
        for mode in ('before', 'after', 'after', 'before'):
            processes()
            result = subprocess.run([str(binaries[mode]), str(backend.resolve())], cwd=out,
                                    env=dict(os.environ, DXVK_LOG_PATH=str(out), DISABLE_VULKAN_OBS_CAPTURE='1'),
                                    check=True, capture_output=True, text=True, timeout=180)
            times = {key: float(value) for line in result.stdout.splitlines() if '_us=' in line
                     for key, value in [line.split('_us=')]}
            assert len(times) == 14 and all(t > 0 for t in times.values())
            checks = [line for line in result.stdout.splitlines() if line.startswith('check ')]
            assert len(checks) == 6 and (not runs or checks == runs[0]['checks']), checks
            runs.append(dict(mode=mode, times=times, checks=checks))
        summary = {}
        for stage in runs[0]['times']:
            a, b = [statistics.median(r['times'][stage] for r in runs if r['mode'] == mode)
                    for mode in ('before', 'after')]
            summary[stage] = dict(before=a, after=b, ratio=a/b)
            print(backend.name, stage, f'{a:.4f} -> {b:.4f} us, {a/b:.2f}x')
        report['backends'].append(dict(backend=backend.name, sha256=hashlib.sha256(backend.read_bytes()).hexdigest(),
                                       runs=runs, summary=summary))
        (out/'results.json').write_text(json.dumps(report, indent=2)+'\n')


if __name__ == '__main__':
    main()
