# northlight-test: requires=windows-gpu,zig,client,d3d9 shared-build=d3d9_gpu_common_build.py
"""Lamp batching must not change shadow strength in the production compositor."""
import os
from pathlib import Path
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
import windows_gpu_guard

windows_gpu_guard.processes()
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
sources = ['world_gi.cpp', 'world_mesh_plan.cpp', 'static_shadow_scene.cpp',
           'settings_overlay.cpp', 'settings_panel.cpp', 'imgui.cpp', 'imgui_draw.cpp',
           'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_dx9.cpp']
exe = out/'lamp-constants.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-O0', '-UNDEBUG',
                '-std=c++17', '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
                *fp.test_include_flags(), '-I'+str(fp.TESTS), str(fp.TESTS/'shadow_lamp_constants_gpu.cpp'),
                *(str(p) for p in common_inputs()), '-luser32', '-luuid', '-o', str(exe)])
# The exe is 32-bit, so the default backend must be too (the bundled dxvk DLLs are 64-bit).
default_backend = fp.system_d3d9() if sys.platform == 'win32' else fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll'
backend = Path(os.environ.get('NORTHLIGHT_TEST_D3D9', str(default_backend)))
run = subprocess.run([str(exe), str(backend), str(out)], cwd=out, env=fp.zig_env(), capture_output=True, text=True)
(out/'gpu.log').write_text(run.stdout+run.stderr, encoding='utf-8')
print(run.stdout, end='')
run.check_returncode()
