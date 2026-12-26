#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client shared-build=d3d9_gpu_common_build.py
"""Point-shadow caster coverage independent of native camera chunks; no game/cache/timings."""
import os,sys,subprocess
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
out=fp.output_dir()/'point-terrain-gpu';out.mkdir(parents=True,exist_ok=False)
exe=out/'point-terrain-gpu.exe'
command=[fp.zig(),'c++','-target',fp.zig_target(),'-O2','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"',*fp.test_include_flags(),fp.TESTS/'point_terrain_coverage_gpu.cpp',*common_inputs(),'-luser32','-luuid','-o',exe]
fp.build_fixture(command,timeout=240)
backends=[fp.system_d3d9(),fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll']
for index,backend in enumerate(backends):
 settings=out/f'settings-{index}';settings.mkdir()
 env={**os.environ,'DXVK_LOG_PATH':str(out),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
 p=subprocess.run([str(exe),str(backend),str(settings)+os.sep],cwd=out,env=env,capture_output=True,text=True,timeout=120)
 (out/f'gpu-{index}.log').write_text(p.stdout+p.stderr);print(p.stdout+p.stderr);assert p.returncode==0,p.returncode
 demand=[line for line in p.stdout.splitlines() if line.startswith('POINT_CONTENT_DEMAND_PASS ')]
 assert len(demand)==2 and all(any(line.endswith(f'attached={a} coldWalks={1-a}') for line in demand) for a in (0,1)), demand
 assert 'POINT_STATIC_ALLOCATION_RECOVERY_PASS unpublished=1 exactFaces=6' in p.stdout
