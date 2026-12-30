# northlight-test: requires=windows-gpu,zig,client,d3d9 timing prebuild shared-build=d3d9_gpu_common_build.py
"""Production point-cube palette instancing against individual shader replay."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[2];sys.path[:0]=[str(ROOT),str(ROOT/'tests')]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
import client_fixtures
from windows_gpu_guard import processes
p=argparse.ArgumentParser(__doc__);p.add_argument('--output',type=Path);p.add_argument('--backend',type=Path,action='append');p.add_argument('--timing',action='store_true');a=p.parse_args()
a.backend=a.backend or [fp.system_d3d9(),fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll'];out=(a.output or fp.output_dir()/'point-palette').resolve();out.mkdir(parents=True,exist_ok=False);client_fixtures.actor_client_programs(out,four_bone=True)
sha=lambda f:hashlib.sha256(f.read_bytes()).hexdigest()
inputs={str(f):sha(f) for f in [*fp.SRC.rglob('*.h'),*fp.SRC.rglob('*.cpp'),*fp.SRC.rglob('*.inl'),ROOT/'tests/point_palette_gpu.cpp',Path(__file__),out/'actor_client_programs.h',*a.backend]}
env={**fp.zig_env(),'DXVK_LOG_PATH':str(out),'DISABLE_VULKAN_OBS_CAPTURE':'1','NORTHLIGHT_POINT_MIXED_REUSE':'1','NORTHLIGHT_FRAME_PARITY_CLOCK':'60','NORTHLIGHT_FRAME_PARITY_SHADOW_BOUNDS':'1'}
sources=['world_gi.cpp','world_mesh_plan.cpp','static_shadow_scene.cpp','settings_overlay.cpp','settings_panel.cpp','imgui.cpp','imgui_draw.cpp','imgui_tables.cpp','imgui_widgets.cpp','imgui_impl_dx9.cpp'];exe=out/'palette.exe'
command=[fp.zig(),'c++','-target',fp.zig_target(),'-O2','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-DIMGUI_USER_CONFIG="northlight_imconfig.h"','-I'+str(out),*fp.test_include_flags(),ROOT/'tests/point_palette_gpu.cpp',*common_inputs(),'-luser32','-luuid','-o',exe]
fp.build_fixture(command,env=env,log=out/'compile.log',timeout=300)
fp.build_only_done()
results=[]
for index,backend in enumerate(a.backend):
    settings=out/str(index);settings.mkdir();games=[g for g in processes() if g['name'].lower().startswith('wow')]
    r=subprocess.run([str(exe),str(backend.resolve()),str(settings)+os.sep,*(['timing'] if a.timing else [])],env=env,capture_output=True,timeout=240)
    log=out/f'gpu-{index}.log';log.write_bytes(r.stdout+r.stderr);print(index,(r.stdout+r.stderr).decode(errors='replace')[-2400:],flush=True);r.check_returncode();assert b'POINT_PALETTE_GPU_PASS' in r.stdout
    assert b'DIRECTIONAL_PALETTE_GPU_PASS' in r.stdout
    assert b'M2_PAGE_GPU_PASS disjoint=3 overlapping=3 cached=1 exactDepth=1' in r.stdout
    assert b'M2_WEIGHTED_GPU_PASS influences=4 zeroLane=1 cached=1 exactDepth=1' in r.stdout
    assert b'POINT_SKIN_CUBE_GPU_PASS faces=6 currentPoses=1 exactDepth=1 partial=1 exactTriangles=1 gaps=1' in r.stdout
    assert b'SHADOW_PALETTE_DEVICE_RESET_PASS' in r.stdout
    assert b'POINT_CASTER_RESOURCES_PASS' in r.stdout
    assert b'SHARED_SHADOW_PROGRAMS_PASS' in r.stdout
    rows=[dict(re.findall(r'(\w+)=([\d.]+)',line)) for line in r.stdout.decode().splitlines() if line.startswith('POINT_PALETTE_TIMING ')]
    order_rows=[dict(re.findall(r'(\w+)=([\d.]+)',line)) for line in r.stdout.decode().splitlines() if line.startswith('POINT_ORDER_TIMING ')]
    repeat_rows=[dict(re.findall(r'(\w+)=([\d.]+)',line)) for line in r.stdout.decode().splitlines() if line.startswith('POINT_REPEAT_POSE_TIMING ')]
    assert r.stdout.count(b'POINT_REPEAT_POSE_GPU_PASS')==2 and (not a.timing or len(repeat_rows)==16)
    assert b'POINT_ORDER_GPU_PASS' in r.stdout
    if b'POINT_MIXED_CACHE_GPU_PASS' in r.stdout:
        assert b'POINT_COMPLETED_FACE_PASS exactDepth=1 movedPose=1 unusedRow=1 reset=1' in r.stdout
    if 'dxvk' in backend.name.lower():
        assert b'POINT_MIXED_CACHE_GPU_PASS' in r.stdout
    results.append(dict(repeat_pose_timing=repeat_rows,order_timing=order_rows,backend=str(backend.resolve()),sha256=sha(backend),concurrent_games=games,log=log.name,timing=rows))
assert all(sha(Path(f))==h for f,h in inputs.items()),'Source changed during oracle'
(out/'validation.json').write_bytes(json.dumps(dict(pass_=True,inputs=inputs,results=results,scope='Actual production renderPointShadow, including frame-local opaque grouping, adjacent-run admission and palette packing, original capture packets and source-envelope proof. Component CPU submission/GPU timestamps/serialized completion only; no gameplay FPS or whole-renderer budget claim.'),indent=2).encode())
