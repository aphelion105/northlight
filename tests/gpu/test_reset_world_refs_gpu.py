#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,d3d9 shared-build=d3d9_gpu_common_build.py
"""Reset a real Device before Present with world depth and admission targets held.

The fixture sets up the references left by terrain admission. Reset must succeed
and clear them. Runs system D3D9 and the configured client's DXVK backends.
"""
import argparse,os,subprocess,sys
from pathlib import Path
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])];import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,default=fp.output_dir()/'reset-world-refs-gpu');p.add_argument('--backend',type=Path,action='append');a=p.parse_args()
out=a.output.resolve();out.mkdir(parents=True,exist_ok=True);fp.use_source_modules()
exe = out / 'reset-world-refs.exe'
command = [fp.zig(), 'c++', '-target', fp.zig_target(), '-O2', '-g0', '-UNDEBUG', '-std=c++17',
           '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
           *fp.test_include_flags(), fp.TESTS / 'reset_world_refs_gpu.cpp', *common_inputs(),
           '-luser32', '-luuid', '-o', exe]
# Retain Zig's native caching for this single translation unit.
with (out / 'compile.log').open('w') as log:
    subprocess.run(command, env=fp.zig_env(), stdout=log, stderr=subprocess.STDOUT, check=True, timeout=600)
backends=a.backend
if not backends:
 backends=[fp.system_d3d9()]
 try:client=fp.client_root()
 except fp.Missing:client=None
 if client:backends+=[b for b in (client/'renderer-backends/dxvk2/dxvk2_d3d9.dll',client/'renderer-backends/dxvk/dxvk_d3d9.dll') if b.is_file()]
failed=[]
for i,backend in enumerate(backends):
 run=out/str(i);run.mkdir(exist_ok=True);(run/'northlight-quality.ini').write_text('[Quality]\nDiagnostics=0\nEffects=0\nHDR=0\n')
 env={**os.environ,'NORTHLIGHT_QUALITY_FILE':str(run/'northlight-quality.ini'),'DXVK_LOG_PATH':str(run),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
 r=subprocess.run([str(exe),str(backend.resolve()),str(run)+os.sep],cwd=run,env=env,capture_output=True,text=True,timeout=180);(run/'gpu.log').write_text(r.stdout+r.stderr);print(r.stdout+r.stderr,flush=True)
 ok=r.returncode==0 and 'RESET_WORLD_REFS_PASS' in r.stdout;print(('PASS ' if ok else 'FAIL ')+f'{backend}: Reset before Present releases the held world depth and admission target',flush=True)
 if not ok:failed.append(str(backend))
sys.exit(1 if failed else 0)
