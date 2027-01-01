# northlight-test: requires=windows-exe,zig slow
"""Frozen/current production Draw* and drawHook bodies: ordered calls, handoff and faults."""

from source_units import source_text
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse,hashlib,json,os,subprocess,sys
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT));import northlight_paths as fp
p=argparse.ArgumentParser(__doc__);p.add_argument('--reference',default='3fc6b718');p.add_argument('--output',type=Path);p.add_argument('--benchmark',action='store_true');a=p.parse_args()
out=a.output or fp.output_dir()/'draw-orchestration';out.mkdir(parents=True,exist_ok=True)
def member(text,signature):
 start=text.index(signature);opening=text.index('{',start);depth=1;end=opening+1
 while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
 return text[start:end]
def members(text):
 signatures=['template<class Draw> void captureModelNormals(', 'template<class Capture,class Draw> HRESULT drawHook(']
 if 'bool opaqueWorldPacket(' in text:signatures.insert(0,'bool opaqueWorldPacket(')
 signatures+=['HRESULT STDMETHODCALLTYPE '+name+'(' for name in ['DrawPrimitive','DrawIndexedPrimitive','DrawPrimitiveUP','DrawIndexedPrimitiveUP']]
 for optional in ['bool hybridNormalAlpha()', 'bool hybridNormalReceiver(', 'template<class Capture> void prepareDraw(', 'template<NorthlightWaterRenderer::UserPointer UserPointer,class Raw,class Draw> void captureGameDraw(']:
  if optional in text:signatures.insert(0,optional)
 return '\n'.join(member(text,s) for s in signatures)
source=fp.src('renderer.cpp');capture_route=fp.src('draw_capture_route.h');fixture=fp.TESTS/'draw_orchestration.cpp';inputs={str(f):hashlib.sha256(f.read_bytes()).hexdigest() for f in [source,fp.src('device_draw_submission.inl'),capture_route,fixture,Path(__file__)]}
old=subprocess.check_output(['git','show',a.reference+':src/proxy/renderer.cpp'],cwd=ROOT).decode('utf-8');current=source_text(source)
assert current.count('if(enabled||uiDrawDiagnostic.left)spellArgs=NorthlightSpellLayer::DrawArgs::')==4,'native aurora admission needs all four draw tuples even with particle/spell features off'
before=members(old);after=members(current)
route_source=capture_route.read_text(encoding='utf-8')
route='\n'.join(member(route_source,signature) for signature in ('inline constexpr bool constantCheckFrame(', 'template<bool userMemory,'))
header=out/'draw_orchestration_routes.h'
def write_routes(target,body,capture=route):target.write_text('namespace NorthlightDrawCapture {\n'+capture+'\n}\nstruct Reference:Base {\n'+before+'\n};\nstruct Current:Base {\n'+body+'\n};\n',encoding='utf-8',newline='\n')
write_routes(header,after)
def run_positive(opt):
 exe=out/(opt+'.exe');cmd=[fp.zig(),'c++','-target','x86-windows-gnu','-'+opt,'-UNDEBUG','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-I'+str(out),*fp.test_include_flags(),fixture,'-o',exe]
 fp.build_fixture(cmd,log=out/(opt+'-build.log'),timeout=300)
 r=subprocess.run([str(exe),*(['benchmark'] if a.benchmark else [])],capture_output=True,timeout=300);(out/(opt+'.log')).write_bytes(r.stdout+r.stderr);print((r.stdout+r.stderr).decode(errors='replace')[-2500:],flush=True);r.check_returncode();assert b'DRAW_ORCHESTRATION_PASS' in r.stdout
 return dict(mode=opt,exit_code=r.returncode)
def run_negative(spec):
 label,needle,replacement=spec
 assert after.count(needle)+route.count(needle)==1
 mdir=out/('neg-'+label);mdir.mkdir(exist_ok=True)
 write_routes(mdir/'draw_orchestration_routes.h',after.replace(needle,replacement,1),route.replace(needle,replacement,1))
 exe=mdir/(label+'.exe');cmd=[fp.zig(),'c++','-target','x86-windows-gnu','-O0','-UNDEBUG','-std=c++17','-Wno-unused-parameter','-I'+str(mdir),*fp.test_include_flags(),fixture,'-o',exe]
 fp.build_fixture(cmd,log=out/(label+'-build.log'),timeout=300)
 r=subprocess.run([str(exe)],capture_output=True,timeout=300);(out/(label+'.log')).write_bytes(r.stdout+r.stderr);assert r.returncode and b'DRAW_ORCHESTRATION_MISMATCH' in r.stdout,label
 print('Rejected',label,flush=True)
 return dict(negative=label,rejected=True)
pos_opts=['O2'] if a.benchmark else ['O2','O0']
neg_specs=[
 ('water-raw','captureWater(vs,UserPointer,draw);','captureWater(vs,UserPointer,raw);'),
 ('terrain-order','if(sharedTerrain)captureWorld(&positions);','if(false)captureWorld(&positions);'),
 ('up-normal-guard','if(!userMemory||materialCapture){','if(true){'),
 ('hdr-failure','if(SUCCEEDED(hr))hdrReplaySky','if(true)hdrReplaySky')] if (not a.benchmark and 'void captureGameDraw(' in after) else []
with ThreadPoolExecutor(max_workers=max(1,min(4,len(pos_opts)+len(neg_specs)))) as pool:
 pos_futs=[pool.submit(run_positive,opt) for opt in pos_opts]
 neg_futs=[pool.submit(run_negative,spec) for spec in neg_specs]
 runs=[f.result() for f in pos_futs]+[f.result() for f in neg_futs]
assert all(hashlib.sha256(Path(f).read_bytes()).hexdigest()==h for f,h in inputs.items())
(out/'validation.json').write_text(json.dumps(dict(pass_=True,reference=a.reference,inputs=inputs,runs=runs,benchmark=a.benchmark,scope='Production adapter/capture/drawHook bodies with recording component boundaries; no game/GPU or effect-algorithm timing.'),indent=2)+'\n',encoding='utf-8')
