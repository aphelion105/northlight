# northlight-test: requires=windows-gpu,zig,client shared-build=d3d9_gpu_common_build.py
"""Compare actual WorldRenderer history, fog and final images with/without fusion."""
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
from scripts.capture_files import read_bytes
from windows_gpu_guard import processes

out = fp.output_dir() / 'world-temporal-merge'
out.mkdir(parents=True, exist_ok=True)
sources = ['world_gi.cpp', 'world_mesh_plan.cpp', 'static_shadow_scene.cpp',
           'settings_overlay.cpp', 'settings_panel.cpp', 'imgui.cpp', 'imgui_draw.cpp',
           'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_dx9.cpp']
backends = [('dxvk', fp.client_root() / 'renderer-backends/dxvk/dxvk_d3d9.dll'),
            ('dxvk2', fp.client_root() / 'renderer-backends/dxvk2/dxvk2_d3d9.dll'),
            ('native', fp.system_d3d9())]
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()


def zero_weight_difference(a, b):
    """Permit one small FP16 RGB rounding step; retain exact alpha/depth."""
    assert a[:20] == b[:20] and len(a) == len(b), 'zero-weight image layout drift'
    if a == b:
        return {'channels': 0, 'max_abs': 0.}
    assert struct.unpack('<5I', a[:20])[3:] == (113, 8), 'zero-weight non-FP16 drift'
    changed, maximum = 0, 0.
    for i, ((x,), (y,)) in enumerate(zip(struct.iter_unpack('<H', a[20:]), struct.iter_unpack('<H', b[20:]))):
        if x == y:
            continue
        assert i % 4 != 3, 'zero-weight alpha drift'
        old, new = (struct.unpack('<e', struct.pack('<H', bits))[0] for bits in (x, y))
        assert math.isfinite(old) and math.isfinite(new), 'zero-weight nonfinite RGB'
        ordered = lambda bits: 0x8000 - (bits & 0x7fff) if bits & 0x8000 else 0x8000 + bits
        delta = abs(old - new)
        assert abs(ordered(x) - ordered(y)) <= 1 and delta <= 2**-12, 'zero-weight RGB exceeds one small FP16 step'
        changed += 1
        maximum = max(maximum, delta)
    return {'channels': changed, 'max_abs': maximum}


# The numeric allowance must reject a second ULP, alpha changes and NaNs.
header = struct.pack('<5I', 0x31524746, 1, 1, 113, 8)
sample = header + struct.pack('<4e', .125, .25, .5, 1)
assert zero_weight_difference(sample, header + struct.pack('<4e', .125 + 2**-13, .25, .5, 1))['channels'] == 1
for rgba in ((.125 + 2**-12, .25, .5, 1), (.125, .25, .5, 1 + 2**-10), (math.nan, .25, .5, 1)):
    try:
        zero_weight_difference(sample, header + struct.pack('<4e', *rgba))
    except AssertionError:
        pass
    else:
        raise AssertionError('zero-weight comparison accepted an invalid control')
inputs = {str(p): sha(p) for p in [Path(__file__), fp.TESTS / 'world_temporal_merge_gpu.cpp',
          fp.TESTS / 'world_removal_alias_gpu.cpp', fp.TESTS / 'world_screen_effects_gpu.cpp',
          fp.SCRIPTS / 'capture_files.py',
          *(p for p in (fp.REPO / 'src').rglob('*') if p.suffix in ('.cpp', '.h', '.inl')),
          *(p for _, p in backends)]}
report = {'pass': False, 'inputs': inputs, 'runs': [], 'comparisons': [],
          'scope': 'Actual renderer, authored moving receivers; no gameplay or timing claim.'}


def run(label, command, cwd):
    processes()
    result = subprocess.run(list(map(str, command)), cwd=cwd,
                            env={**fp.zig_env(), 'DISABLE_VULKAN_OBS_CAPTURE': '1',
                                 'DXVK_LOG_PATH': str(cwd)}, capture_output=True, text=True, timeout=300)
    (cwd / (label + '.log')).write_text(result.stdout + result.stderr, encoding='utf-8')
    assert result.returncode == 0, (label, (result.stdout + result.stderr)[-2500:])
    return result.stdout


try:
    exe = out / 'temporal.exe'
    fp.build_fixture([fp.zig(), 'c++', '-target', fp.zig_target(), '-O2', '-UNDEBUG', '-std=c++17',
                   '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
                   *fp.test_include_flags(), '-I' + str(fp.TESTS), fp.TESTS / 'world_temporal_merge_gpu.cpp',
                   *common_inputs(), '-luser32', '-luuid', '-o', exe], log=out/'compile.log')
    for name, backend in backends:
        modes = {'reference': 'r', 'merged': 'm', 'zero-weight': 'z'}
        if name == 'native' and fp.test_arch() == 'x86':
            modes['native'] = 'n'
        for mode, directory in modes.items():
            folder = out / name / directory
            folder.mkdir(parents=True, exist_ok=True)
            # Diagnostics append a session directory and SHA-256 blob names.
            # Keep paths inside the child process relative to its own output.
            with fp.short_path(folder) as short:   # captures add ~170 characters below the working folder; stay under MAX_PATH
                text = run('gpu', [exe, backend, '.', mode], short)
            result = next(line for line in text.splitlines() if line.startswith('WORLD_TEMPORAL_MERGE_PASS'))
            report['runs'].append({'backend': name, 'mode': mode, 'result': result})
            print(name, result, flush=True)

        def images(mode):
            folder = out / name / modes[mode]
            paths = [p for p in folder.rglob('*.fgr') if not p.name.endswith('-removal.fgr')]
            result = {('diagnostics/' if 'northlight-diagnostics' in p.parts else '') + p.name: p for p in paths}
            assert len(result) == len(paths), 'ambiguous image identity'
            return result

        merged_images, optimized_images = images('merged'), images('zero-weight')
        assert merged_images.keys() == optimized_images.keys()
        if 'native' in modes:
            native_images = images('native')
            assert native_images.keys() == merged_images.keys()
            for key, path in merged_images.items():
                assert read_bytes(path) == read_bytes(native_images[key]), key
            report['native_exact_images'] = len(native_images)
        zero_differences = []
        for key, path in merged_images.items():
            difference = zero_weight_difference(read_bytes(path), read_bytes(optimized_images[key]))
            if difference['channels']:
                zero_differences.append({'image': key, **difference})
        before, after = images('reference'), images('merged')
        assert before.keys() == after.keys() and len(before) >= 180
        differences = []
        for key, path in before.items():
            a, b = read_bytes(path), read_bytes(after[key])
            assert a[:20] == b[:20] and len(a) == len(b), key
            if a == b:
                continue
            assert struct.unpack('<5I', a[:20])[3:] == (113, 8), key
            x, y = list(struct.iter_unpack('<e', a[20:])), list(struct.iter_unpack('<e', b[20:]))
            maximum = 0.
            for i, ((old,), (new,)) in enumerate(zip(x, y)):
                delta = abs(old - new)
                assert delta <= .002 + .001 * abs(old), (key, i, old, new)
                if i % 4 == 3:
                    assert a[20 + i*2:22 + i*2] == b[20 + i*2:22 + i*2], (key, 'alpha')
                maximum = max(maximum, delta)
            differences.append({'image': key, 'max_abs': maximum})
        report['comparisons'].append({'backend': name, 'images': len(before), 'rgb_differences': differences,
                                      'zero_weight_rgb_rounding': zero_differences})
    assert all(sha(Path(p)) == digest for p, digest in inputs.items()), 'source drift'
    report['pass'] = True
finally:
    (out / 'validation.json').write_text(json.dumps(report, indent=2) + '\n')
print('WORLD_TEMPORAL_MERGE_GPU_PASS')
