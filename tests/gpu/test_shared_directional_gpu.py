#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,d3d9
# A desktop RTX 3080 reported WATCHDOG 4400 during the original continuous benchmark.
# Keep the full workload and drain the queue between short timed chunks when --benchmark is set.
"""Shared shadow resolve versus the existing actor/world passes, including GPU timing."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT/'tests'), str(ROOT/'scripts/shaders')]
import northlight_paths as fp
from scripts.shaders.shader_sources import source_files, world_source_bytes
from shader_compiler import Compiler, validate_assembly
from validate_native_scene_trace import processes


def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument('--images-only', action='store_true', help='Compare all images without the repeated GPU timing draws (default unless --benchmark)')
    p.add_argument('--benchmark', action='store_true', help='Run the repeated 1080p GPU timing draws')
    p.add_argument('--shader-source', type=Path, default=fp.SHADERS/'world_effects.hlsl')
    p.add_argument('--backend', type=Path, action='append')
    p.add_argument('--output', type=Path, default=fp.output_dir()/'shared-directional')
    a = p.parse_args()
    images_only = a.images_only or not a.benchmark
    out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    exe = out/'shared-directional.exe'
    cmd = [str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17','-O2','-UNDEBUG','-Wno-return-type',*map(str,fp.test_include_flags()),str(fp.TESTS/'shared_directional_gpu.cpp'),'-luser32','-o',str(exe)]
    fp.build_fixture(cmd,log=out/'compile.log',timeout=180)
    fp.build_only_done()
    running = processes()
    inputs = [a.shader_source, *source_files(fp.SHADERS/'world_effects.hlsl'),
              fp.TESTS/'shared_directional_gpu.cpp', fp.TESTS/'composite_distance_gpu.cpp',
              fp.src('gpu_frame_timer.h'), Path(__file__)]
    hashes = lambda: {str(path.resolve()): hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs}
    before = hashes()
    source = out/'shared.hlsl'
    source.write_bytes(world_source_bytes(a.shader_source) + b'\nsampler2D ReferenceActor:register(s8);\nsampler2D ReferenceWorld:register(s9);\nfloat4 CombineReference(float2 uv:TEXCOORD0):COLOR0 {float v=min(tex2Dlod(ReferenceActor,float4(uv,0,0)).r,tex2Dlod(ReferenceWorld,float4(uv,0,0)).r);return float4(v,v,v,1);}\n')
    (out/'auto_bump_normal.hlsl').write_bytes((fp.SHADERS/'auto_bump_normal.hlsl').read_bytes())
    compiler = Compiler(allow_compatible_binary=True)
    report = {'images_only': images_only, 'scope':'Authored 1920x1080 resolve workload; no gameplay FPS claim. Baseline timing excludes the comparison-only combine draw.',
              'source_sha256':before[str(a.shader_source.resolve())], 'inputs':before,
              'game_running':any(p['name'].lower() in ('wow.exe','wow64.exe') for p in running),
              'compiler':compiler.provenance, 'shaders':{}, 'cases':[]}
    if not images_only:
        report['timing'] = {'method':'Sum of chunk intervals per block divided by iterations, excluding queue drains.',
                            'iterations_per_block':256, 'chunks_per_block':32, 'iterations_per_chunk':8,
                            'max_draws_per_chunk':16}
    default_source = a.shader_source.resolve() == (fp.SHADERS/'world_effects.hlsl').resolve()
    for entry in ('ActorShadow','DirectionalShadow','CombineReference','UnifiedDirectionalShadow'):
        prebuilt_bin = fp.COMPILED/(entry+'.bin')
        prebuilt_asm = fp.COMPILED/(entry+'.bin.asm')
        if default_source and entry != 'CombineReference' and prebuilt_bin.is_file() and prebuilt_asm.is_file():
            (out/(entry+'.bin')).write_bytes(prebuilt_bin.read_bytes())
            asm_path = prebuilt_asm
        else:
            compiler.compile(source,entry,'ps_3_0',out/(entry+'.bin'))
            asm_path = out/(entry+'.bin.asm')
        report['shaders'][entry] = validate_assembly(asm_path,'ps_3_0',slot_limit=1024 if entry=='UnifiedDirectionalShadow' else 512)
    for i,backend in enumerate(a.backend or [fp.system_d3d9(),fp.client_root()/'renderer-backends/dxvk2/dxvk2_d3d9.dll',fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll']):
        run=out/str(i);run.mkdir();(run/'dxvk.conf').write_text('d3d9.presentInterval = 0\ndxvk.enableStateCache = False\n')
        env=os.environ.copy();env.update(DXVK_CONFIG_FILE=str(run/'dxvk.conf'),DXVK_LOG_PATH=str(run),DISABLE_VULKAN_OBS_CAPTURE='1')
        cmd=[str(exe),str(backend.resolve()),str(out)+os.sep]
        if images_only:
            cmd.append('--images-only')
        result=subprocess.run(cmd,env=env,cwd=run,capture_output=True,text=True,timeout=240,creationflags=subprocess.CREATE_NO_WINDOW)
        text=result.stdout+result.stderr;(run/'gpu.log').write_text(text)
        print(text[-1800:],flush=True)
        assert result.returncode==0 and 'SHARED_DIRECTIONAL_PASS cases=60 ' in text, result.returncode
        adapter=next(line for line in text.splitlines() if line.startswith('ADAPTER '))
        print(backend,adapter,flush=True)
        case={'backend':str(backend),'adapter':adapter,'log':str(run/'gpu.log')}
        if images_only:
            assert 'TIMING ' not in text
            report['cases'].append(case)
            continue
        rows=[dict(re.findall(r'(\w+)=([^ ]+)',line)) for line in text.splitlines() if line.startswith('TIMING ')]
        shapes=(0,1,2,4,7)
        assert [(int(r['shape']),int(r['block'])) for r in rows]==[(s,b) for s in shapes for b in range(16)]
        timing=report['timing']
        for r in rows:
            block=int(r['block'])
            assert int(r['warm'])==(block<4) and int(r['unified'])==(block%4 in (1,2)), r
            assert int(r['iterations'])==timing['iterations_per_block'], r
            assert int(r['chunks'])==timing['chunks_per_block'] and int(r['chunkIterations'])==timing['iterations_per_chunk'], r
            gpu=float(r['gpuMs'])
            assert math.isfinite(gpu) and gpu>0, r
        rows=[r for r in rows if r['warm']=='0']
        observed=[]
        for shape in shapes:
            record={'shape':shape}
            for mode in (0,1):
                samples=[float(r['gpuMs']) for r in rows if int(r['shape'])==shape and int(r['unified'])==mode]
                assert len(samples)==6
                record['shared_ms' if mode else 'baseline_ms']=statistics.median(samples)
            observed.append(record)
        report['cases'].append(dict(case,observed_gpu_times=observed,uncontended_timing_valid=not report['game_running']))
    assert hashes()==before, 'Source changed during the GPU test'
    report['pass']=True
    (out/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
    print('PASS',out)


if __name__=='__main__':
    main()
