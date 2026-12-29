#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig
"""Sun HDR emission, daytime adaptation and horizon regression with failing controls."""
import argparse,hashlib,json,os,subprocess,sys
from pathlib import Path
sys.path[:0]=[str(Path(__file__).resolve().parents[1]),str(Path(__file__).resolve().parents[1]/'scripts/shaders')]
import northlight_paths as fp
from shader_compiler import Compiler
from windows_gpu_guard import processes

def main():
    p=argparse.ArgumentParser(__doc__)
    p.add_argument('--dxvk2',type=Path,default=fp.client_root()/'renderer-backends/dxvk2/dxvk2_d3d9.dll')
    p.add_argument('--dxvk3',type=Path,default=fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll')
    p.add_argument('--output',type=Path,default=fp.output_dir()/'hdr-sun')
    a=p.parse_args();processes();out=a.output.resolve()
    if fp.is_client(out):raise SystemExit('Use an isolated test output directory.')
    out.mkdir(parents=True,exist_ok=True);source=fp.SHADERS/'celestial_disc_effects.hlsl'
    wrong=source.read_text(encoding='utf-8')
    wrong=wrong.replace('rawDepth>=1.0-1.0/16777216.0','saturate((rawDepth-DiscImage.z)*DiscImage.w)>=.99999994').replace('rawDepth<1.0-1.0/16777216.0','saturate((rawDepth-DiscImage.z)*DiscImage.w)<.99999994')
    expression='if(DiscEmission.w>.5){encoded=glowShoulder(alpha,encoded);if(DiscPolicy.x>1.5)encoded=discDecode(encoded);}'
    assert expression in wrong;wrong=wrong.replace(expression,'if(DiscEmission.w>.5)encoded=DiscPolicy.x>1.5?8*alpha*discDecode(encoded):glowShoulder(alpha,encoded);')
    # Retain the former veil transfer as an independent failing control.
    expression='float3 encoded=glowShoulder(alpha,DiscGlowHue.rgb);if(DiscPolicy.x>1.5)encoded=discDecode(encoded);'
    assert expression in wrong;wrong=wrong.replace(expression,'float3 encoded=DiscPolicy.x>1.5?1-exp2(-1.442695*max(alpha,0)*discDecode(DiscGlowHue.rgb)):glowShoulder(alpha,DiscGlowHue.rgb);')
    counter=out/'wrong-celestial.hlsl';counter.write_text(wrong,encoding='utf-8',newline='\n');compiler=Compiler(allow_compatible_binary=True)
    files=[]
    for name in ('CelestialDiscPS','CelestialVeilPS'):
        binary=out/('wrong-'+name+'.bin');compiler.compile(counter,name,'ps_3_0',binary);files.append(binary)
    dim=source.read_text(encoding='utf-8').replace('(moon?.5:1)*DiscGlowHue.w','.5*DiscGlowHue.w')
    assert dim!=source.read_text(encoding='utf-8')
    dim_source=out/'dim-solar-core.hlsl';dim_source.write_text(dim,encoding='utf-8',newline='\n')
    dim_binary=out/'dim-solar-core.bin';compiler.compile(dim_source,'CelestialDiscPS','ps_3_0',dim_binary);files.append(dim_binary)
    profile=fp.SHADERS/'celestial_glare_profile.hlsli'
    original=profile.read_text(encoding='utf-8')
    assert original.count('SunHdrScale=32')==1
    include='#include "celestial_glare_profile.hlsli"'
    disc=source.read_text(encoding='utf-8')
    assert disc.count(include)==1
    weak=disc.replace(include,original.replace('SunHdrScale=32','SunHdrScale=8'))
    weak_source=out/'weak-daylight-sun.hlsl';weak_source.write_text(weak,encoding='utf-8',newline='\n')
    weak_binary=out/'weak-daylight-sun.bin';compiler.compile(weak_source,'CelestialDiscPS','ps_3_0',weak_binary);files.append(weak_binary)
    binary=out/'hdr_sun_glare_gpu.exe'
    fp.build_fixture([str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17','-O2','-fno-rtti',*fp.include_flags(),str(fp.TESTS/'hdr_sun_glare_gpu.cpp'),'-luser32','-o',str(binary)])
    digest=lambda path:hashlib.sha256(path.read_bytes()).hexdigest()
    report=dict(source_sha256=digest(source),profile_sha256=digest(profile),harness_sha256=digest(fp.TESTS/'hdr_sun_glare_gpu.cpp'),
                executable_sha256=digest(binary),production_header_sha256=digest(fp.GENERATED/'celestial_disc_compiled_shaders.h'),
                counterfactual_source_sha256=digest(counter),counterfactual_shaders_sha256={p.name:digest(p) for p in files},
                compiler=compiler.provenance,runs=[],game_launched=False,client_modified=False)
    for name,backend in [('native',fp.system_d3d9()),('dxvk2',a.dxvk2),('dxvk3',a.dxvk3)]:
        folder=out/name;folder.mkdir(exist_ok=True)
        r=subprocess.run([str(binary),str(backend.resolve()),*map(str,files)],cwd=folder,env=dict(os.environ,DXVK_LOG_PATH=str(folder)),capture_output=True,text=True,timeout=60)
        (out/(name+'.log')).write_text(r.stdout+r.stderr,encoding='utf-8');report['runs'].append(dict(backend=name,backend_sha256=digest(backend),exit_code=r.returncode,stdout=r.stdout))
        (out/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
        print(name,r.stdout.strip(),flush=True)
        if r.returncode or 'HDR_SUN_GPU_PASS' not in r.stdout:raise SystemExit(r.stdout+r.stderr)

if __name__=='__main__':main()
