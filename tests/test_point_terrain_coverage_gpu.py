#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client shared-build=d3d9_gpu_common_build.py
"""Point-shadow caster coverage independent of native camera chunks; no game/cache/timings."""
import argparse,os,sys,subprocess
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--backend',action='append',type=Path,help='Path to a D3D9 backend of the selected architecture. May be repeated.')
args=parser.parse_args()
out=fp.output_dir()/'point-terrain-gpu';out.mkdir(parents=True,exist_ok=False)
exe=out/'point-terrain-gpu.exe'
command=[fp.zig(),'c++','-target',fp.zig_target(),'-O2','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"',*fp.test_include_flags(),fp.TESTS/'point_terrain_coverage_gpu.cpp',*common_inputs(),'-luser32','-luuid','-o',exe]
fp.build_fixture(command,timeout=240)
backends=[path.resolve(strict=True) for path in args.backend] if args.backend else [fp.system_d3d9(),fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll']
for index,backend in enumerate(backends):
 settings=out/f'settings-{index}';settings.mkdir()
 env={**os.environ,'DXVK_LOG_PATH':str(out),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
 p=subprocess.run([str(exe),str(backend),str(settings)+os.sep],cwd=out,env=env,capture_output=True,text=True,timeout=120)
 (out/f'gpu-{index}.log').write_text(p.stdout+p.stderr);print(p.stdout+p.stderr);assert p.returncode==0,p.returncode
 demand=[line for line in p.stdout.splitlines() if line.startswith('POINT_CONTENT_DEMAND_PASS ')]
 assert len(demand)==2 and all(any(line.endswith(f'attached={a} coldWalks={1-a}') for line in demand) for a in (0,1)), demand
 assert 'POINT_STATIC_ALLOCATION_RECOVERY_PASS unpublished=1 exactFaces=6' in p.stdout
 if 'POINT_MOVING_BASE_SKIP requires-min-and-pair' not in p.stdout:
  assert 'POINT_MOVING_BASE_PASS poses=4 faces=6 static=exact replay=exact allocations=0 stopped=exact' in p.stdout
  assert 'POINT_MOVING_REFILL_PASS independent=1 failure=1 recovered=1 capabilities=3 departed=1' in p.stdout
  assert p.stdout.count('POINT_MOVING_BASE actors=')==8
 assert 'POINT_INNER_GPU_PASS static=exact replay=exact skipped=deferred partial=reset smallMotion=refreshed fixture=unchanged' in p.stdout
 assert 'POINT_SHARED_RECOVERY_PASS lamps=64 sharedAttempts=1 repeatedAttempts=2 privateFailure=isolated' in p.stdout
