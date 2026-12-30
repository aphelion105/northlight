# northlight-test: requires=windows-gpu,zig,client,d3d9 shared-build=d3d9_gpu_common_build.py
"""Actual pass selection, AO image parity and godray/medium separation; no game FPS claim."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
from windows_gpu_guard import processes

out = fp.output_dir() / 'celestial-controls'
out.mkdir(parents=True, exist_ok=False)
backend = Path(os.environ.get('NORTHLIGHT_TEST_D3D9', fp.client_root() / 'renderer-backends/dxvk/dxvk_d3d9.dll'))
sources = ['world_gi.cpp', 'world_mesh_plan.cpp', 'static_shadow_scene.cpp', 'settings_overlay.cpp', 'settings_panel.cpp',
           'imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_dx9.cpp']
env = {**fp.zig_env(), 'DISABLE_VULKAN_OBS_CAPTURE': '1', 'DXVK_LOG_PATH': str(out),
       'DXVK_CONFIG': 'd3d9.customVendorId = 1002; dxvk.allowFse = False; d3d9.presentInterval = 0'}
report = {'pass': False, 'game_fps_measured': False, 'runs': []}
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
inputs = {str(p): sha(p) for p in [*fp.SRC.rglob('*.h'), *fp.SRC.rglob('*.cpp'), *fp.SRC.rglob('*.inl'),
          fp.TESTS/'celestial_controls_gpu.cpp', fp.TESTS/'world_screen_effects_gpu.cpp', Path(__file__), backend]}

def run(label, command, cwd=out, extra=None):
    processes()
    result = subprocess.run(list(map(str, command)), cwd=cwd, env={**env, **(extra or {})}, capture_output=True, text=True, timeout=300)
    (out/(label+'.log')).write_text(result.stdout+result.stderr, encoding='utf-8')
    report['runs'].append({'label': label, 'exit_code': result.returncode})
    print(label, result.returncode, (result.stdout+result.stderr)[-2500:], flush=True)
    result.check_returncode()
    return result.stdout

try:
    exe = out/'celestial-controls.exe'
    fp.build_fixture([fp.zig(), 'c++', '-target', fp.zig_target(), '-O0', '-UNDEBUG', '-std=c++17',
                   '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
                   *fp.test_include_flags(), fp.TESTS/'celestial_controls_gpu.cpp',
                   *common_inputs(), '-luser32', '-luuid', '-o', exe], log=out/'compile.log')
    def run_msaa(msaa):
        settings = out/f'settings-{msaa}'
        settings.mkdir()
        text = run(f'gpu-{msaa}', [exe, backend, settings], settings, {'NORTHLIGHT_TEST_MSAA': str(msaa), 'DXVK_LOG_PATH': str(settings)})
        assert 'AO_BASE_PARITY_PASS' in text and 'GODRAYS_PASS' in text
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(run_msaa, [0, 2]))
    report['pass'] = True
finally:
    report['inputs_unchanged'] = all(sha(Path(p)) == value for p, value in inputs.items())
    report['pass'] &= report['inputs_unchanged']
    (out/'validation.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
assert report['pass']
