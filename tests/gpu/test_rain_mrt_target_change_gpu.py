#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,d3d9 shared-build=d3d9_gpu_common_build.py
"""Real Device target changes while the rain mask holds render target 1: the game's
SetRenderTarget and SetDepthStencilSurface unbind the mask first, and a render target 1
the game binds itself survives the next draw's unbind. Runs the system D3D9 and, when a
client is configured, its DXVK backends."""
from concurrent.futures import ThreadPoolExecutor
import argparse,os,subprocess,sys
from pathlib import Path
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])];import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
from renderer.build_packages import pe_machine
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,default=fp.output_dir()/'rain-mrt-target-change-gpu');p.add_argument('--arch',choices=('x86','x64'),default='x86');p.add_argument('--backend',type=Path,action='append');a=p.parse_args()
out=a.output.resolve();out.mkdir(parents=True,exist_ok=True);fp.use_source_modules()
exe=out/'rain-mrt-target-change.exe'
water=fp.REPO/'tideglass'
target=('x86_64' if a.arch=='x64' else 'x86')+'-windows-gnu'
command=[fp.zig(),'c++','-target',target,'-O0','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"',*fp.test_include_flags(),
         *['-I'+str(water/folder) for folder in ('src','integrations','generated')],
         fp.TESTS/'rain_mrt_target_change_gpu.cpp',*common_inputs(target),water/'src/surface_depth.cpp',water/'src/screen_pass.cpp',
         '-luser32','-luuid',*(['-ld3d11','-ldxgi'] if a.arch=='x64' else []),'-o',exe]
fp.build_fixture(command,log=out/'compile.log',timeout=600)
backends=a.backend
if not backends:
 backends=[Path(os.environ['WINDIR'])/('System32' if a.arch=='x64' else 'SysWOW64')/'d3d9.dll']
 try:client=fp.client_root()
 except fp.Missing:client=None
 machine=0x8664 if a.arch=='x64' else 0x14c
 if client:backends+=[b for b in (client/'renderer-backends/dxvk2/dxvk2_d3d9.dll',client/'renderer-backends/dxvk/dxvk_d3d9.dll') if b.is_file() and pe_machine(b.read_bytes())==machine]
def run_backend(item):
 i,backend=item
 run=out/str(i);run.mkdir(exist_ok=True);(run/'northlight-quality.ini').write_text('[Quality]\nDiagnostics=0\nEffects=0\nHDR=0\n')
 env={**os.environ,'NORTHLIGHT_QUALITY_FILE':str(run/'northlight-quality.ini'),'DXVK_LOG_PATH':str(run),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
 r=subprocess.run([str(exe),str(backend.resolve()),str(run)+os.sep],cwd=run,env=env,capture_output=True,text=True,timeout=180);(run/'gpu.log').write_text(r.stdout+r.stderr);print(r.stdout+r.stderr,flush=True)
 ok=r.returncode==0 and 'RAIN_MRT_TARGET_CHANGE_PASS' in r.stdout
 print(('PASS ' if ok else 'FAIL ')+f'{backend}: game target changes unbind the rain mask from render target 1',flush=True)
 return None if ok else str(backend)
with ThreadPoolExecutor(max_workers=len(backends)) as pool:
 failed=[f for f in pool.map(run_backend,enumerate(backends)) if f]
sys.exit(1 if failed else 0)
