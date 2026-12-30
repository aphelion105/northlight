#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Replay production celestial shaders against archived project bytecode; no game data."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import math,os,struct,subprocess,sys
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

out=fp.output_dir();out.mkdir(parents=True,exist_ok=True)
baseline=fp.TESTS/'fixtures/celestial-before'
backend=os.environ.get('NORTHLIGHT_TEST_D3D9',str(fp.client_root()/'renderer-backends/dxvk2/dxvk2_d3d9.dll'))
moon=out/'synthetic-moon.fct';size=128;pixels=bytearray()
for y in range(size):
    for x in range(size):
        radius=math.hypot((x+.5-size/2)/(size/2),(y+.5-size/2)/(size/2))
        pixels.extend((190,190,190,255 if radius<.9 else 0))
moon.write_bytes(struct.pack('<4I',0x31544346,1,size,size)+pixels)
cases=[('sky_layer_capture_gpu.cpp',[]),
       ('glare_wall_gpu.cpp',[]),
       ('celestial_occlusion_gpu.cpp',['sky-before-CelestialDiscPS.bin','sky-before-CelestialVeilPS.bin']),
       ('celestial_cloud_order_gpu.cpp',['sky-before-CelestialDiscPS.bin',moon]),
       ('celestial_sky_restore_gpu.cpp',['sky-before-CelestialDiscPS.bin',moon]),
       ('celestial_diffuse_bloom_gpu.cpp',['sky-opaque-CelestialVeilPS.bin','sky-before-CelestialVeilPS.bin']),
       ('celestial_fog_occlusion_gpu.cpp',['sky-before-WorldFog.bin'])]
def run_case(item):
    source,arguments=item
    exe=out/(Path(source).stem+'.exe')
    fp.build_fixture([str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17','-O1','-UNDEBUG',
                    '-Wno-return-type',*fp.include_flags(),str(fp.TESTS/source),'-luser32','-o',str(exe)])
    args=[str(argument if isinstance(argument,Path) else baseline/argument) for argument in arguments]
    run_dir=out/Path(source).stem
    run_dir.mkdir(exist_ok=True)
    env={**os.environ,'DXVK_LOG_PATH':str(run_dir),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
    subprocess.run([str(exe),backend,*args],cwd=run_dir,env=env,check=True,timeout=90)
with ThreadPoolExecutor(max_workers=4) as pool:
    list(pool.map(run_case,cases))
print('PASS seven celestial production-shader and layer-capture replay families')
