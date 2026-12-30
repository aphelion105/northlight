#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client,d3d9 shared-build=d3d9_gpu_common_build.py
"""Production flash shadow maps and native model replay; no game or benchmarks."""
from concurrent.futures import ThreadPoolExecutor
import os,sys,subprocess
from pathlib import Path
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
out=fp.output_dir()/'flash-shadow-gpu';out.mkdir(parents=True,exist_ok=True)
exe=out/'flash-shadow-gpu.exe'
command=[fp.zig(),'c++','-target',fp.zig_target(),'-O0','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"',*fp.test_include_flags(),fp.TESTS/'flash_shadow_gpu.cpp',*common_inputs(),'-luser32','-luuid','-o',exe]
fp.build_fixture(command,timeout=240)
if '--compile-only' in sys.argv:raise SystemExit(0)
backends=[fp.system_d3d9(),fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll']
def run_backend(item):
    index,backend=item
    settings=out/f'settings-{index}';settings.mkdir(exist_ok=True)
    env={**os.environ,'DXVK_LOG_PATH':str(settings),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
    p=subprocess.run([str(exe),str(backend),str(settings)+os.sep],cwd=settings,env=env,capture_output=True,text=True,timeout=90)
    (out/f'gpu-{index}.log').write_text(p.stdout+p.stderr);print(p.stdout+p.stderr);assert p.returncode==0,p.returncode
with ThreadPoolExecutor(max_workers=len(backends)) as pool:
    list(pool.map(run_backend,enumerate(backends)))
