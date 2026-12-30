#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client,d3d9 shared-build=d3d9_gpu_common_build.py
"""Moving near casters remain current with retained environment shadows."""
import argparse,json,os,subprocess,sys
from pathlib import Path
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
sys.path.insert(0,str(fp.TESTS))
from validate_native_scene_trace import processes
p=argparse.ArgumentParser(__doc__);p.add_argument('--output',type=Path,default=fp.output_dir()/'near-shadow-interval-gpu');p.add_argument('--backend',action='append');a=p.parse_args()
if not a.backend:a.backend=[os.environ.get('NORTHLIGHT_TEST_D3D9',str(fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll'))]
out=a.output.resolve();out.mkdir(parents=True,exist_ok=True);processes()
env=fp.zig_env()
for key,folder in [('TEMP','temp'),('TMP','temp'),('DXVK_SHADER_CACHE_PATH','shader-cache'),('DXVK_STATE_CACHE_PATH','state-cache')]:
    (out/folder).mkdir(exist_ok=True);env[key]=str(out/folder)
env.update(DXVK_LOG_PATH=str(out),DISABLE_VULKAN_OBS_CAPTURE='1')
exe=out/'near-interval.exe'
command=[str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17','-O2','-UNDEBUG','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"',*fp.test_include_flags(),str(fp.TESTS/'near_shadow_interval_gpu.cpp'),*(str(p) for p in common_inputs()),'-luser32','-luuid','-o',str(exe)]
fp.build_fixture(command,env=env,log=out/'compile.log',timeout=300)
results=[]
for index,backend in enumerate(a.backend):
    processes();run=subprocess.run([str(exe),str(Path(backend).resolve())],cwd=out,env=env,capture_output=True,text=True,timeout=120,creationflags=subprocess.CREATE_NO_WINDOW)
    text=run.stdout+run.stderr;(out/f'gpu-{index}.log').write_text(text);print(text,flush=True)
    assert run.returncode==0 and all(marker in text for marker in (
        'NEAR_INTERVAL_PASS','ACTOR_SETTINGS_PASS','DIRECTIONAL_TARGETS_PASS',
        'ALPHA_RESOURCE_RETRY_PASS','FLIGHT_SHADOW_PASS','INTERIOR_SHADOW_PASS'))
    results.append({'backend':backend,'output':text})
(out/'validation.json').write_text(json.dumps({'pass':True,'game_launched':False,'results':results},indent=2)+'\n')
