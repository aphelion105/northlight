#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Actual capture flush: MRT continuity, near-only writes, viewport/depth and error restoration."""
import argparse,hashlib,json,os,subprocess,sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
p=argparse.ArgumentParser(__doc__)
p.add_argument('--headers',type=Path)
p.add_argument('--output',type=Path)
p.add_argument('--x64',action='store_true',help='Run the same capture fixture in a 64-bit process')
a=p.parse_args()
target='x86_64-windows-gnu' if a.x64 else 'x86-windows-gnu'
out=a.output or fp.output_dir()/('capture-targets-x64' if a.x64 else 'capture-targets');out.mkdir(parents=True,exist_ok=True)
headers=a.headers or fp.src('auto_bump_renderer.h').parent
reference=(fp.TESTS/'displacement_state_reuse.cpp').read_text().split('int main(')[0]
reference=reference.replace('struct MaterialCaptureStateTestAccess {','struct MaterialCaptureStateTestAccess {\n static void replayBindings();static void replayConstantRanges();static void captureTargets();')
(out/'material_bindings_reference.h').write_bytes(reference.encode())
watch=[headers/'auto_bump_renderer.h',fp.TESTS/'displacement_state_reuse.cpp',fp.TESTS/'test_material_capture_targets.cpp',fp.TESTS/'test_material_batch_bindings.cpp',Path(__file__)]
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest();inputs={str(p):sha(p) for p in watch}
header=(headers/'auto_bump_renderer.h').read_text()
pos_specs=[('O2',['-O2']),('O0',['-O0'])]
neg_specs=[
 ('far-write','D3DRS_COLORWRITEENABLE1,packet->occlusion?15:0);step(result);','D3DRS_COLORWRITEENABLE1,15);step(result);','CAPTURE_TARGET_WRITE_MISMATCH'),
 ('viewport','boundAuxiliary=attachAuxiliary;viewportKnown=false;','boundAuxiliary=attachAuxiliary;','CAPTURE_TARGET_VIEWPORT_MISMATCH'),
 ('up-mask','vertexKnown=indexKnown=false;auxiliaryWritesKnown=false;','vertexKnown=indexKnown=false;','CAPTURE_TARGET_WRITE_MISMATCH'),
 ('caps','auxiliary&&occlusionTarget&&independentCaptureWrites','auxiliary&&occlusionTarget','CAPTURE_TARGET_WRITE_MISMATCH')]
for name,old,new,_ in neg_specs:
 assert header.count(old)==1,(name,old)
 folder=out/('negative-'+name);folder.mkdir(exist_ok=True);(folder/'auto_bump_renderer.h').write_bytes(header.replace(old,new).encode())

def run_pos(spec):
 mode,flags=spec;exe=out/(mode+'.exe')
 command=[str(fp.zig()),'c++','-target',target,'-std=c++17','-UNDEBUG','-Wno-microsoft-exception-spec','-Wno-return-type',*flags,'-I',str(headers),'-I',str(out),*fp.test_include_flags(),str(fp.TESTS/'test_material_capture_targets.cpp'),'-luser32','-luuid','-o',str(exe)]
 fp.build_fixture(command)
 r=subprocess.run([str(exe)],capture_output=True,text=True);(out/(mode+'.log')).write_text(r.stdout+r.stderr);print((r.stdout+r.stderr)[-3000:],flush=True);r.check_returncode();assert 'CAPTURE_TARGETS_PASS' in r.stdout
 return mode

def run_neg(spec):
 name,_,_,reason=spec;folder=out/('negative-'+name);exe=folder/'test.exe'
 fp.build_fixture([str(fp.zig()),'c++','-target',target,'-std=c++17','-UNDEBUG','-O2','-Wno-microsoft-exception-spec','-Wno-return-type','-I',str(folder),'-I',str(out),*fp.test_include_flags(),str(fp.TESTS/'test_material_capture_targets.cpp'),'-luser32','-luuid','-o',str(exe)])
 r=subprocess.run([str(exe),*(['no-faults'] if name=='caps' else [])],capture_output=True,text=True);(folder/'result.log').write_text(r.stdout+r.stderr);assert r.returncode!=0 and reason in r.stderr,(name,r.stdout[-1000:],r.stderr)
 return name

with ThreadPoolExecutor(max_workers=min(6,os.cpu_count() or 4)) as pool:
 pos_futs=[pool.submit(run_pos,s) for s in pos_specs]
 neg_futs=[pool.submit(run_neg,s) for s in neg_specs]
 runs=[f.result() for f in pos_futs]
 negatives=[f.result() for f in neg_futs]
assert all(sha(Path(p))==h for p,h in inputs.items())
(out/'validation.json').write_text(json.dumps({'pass':True,'target':target,'inputs':inputs,'modes':runs,'negative_controls':negatives,'game_launched':False,'GPU_used':False},indent=2)+'\n')
