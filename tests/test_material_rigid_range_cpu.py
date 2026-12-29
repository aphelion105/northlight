# northlight-test: requires=windows-exe,zig timing prebuild
"""Current rigid range admission versus its frozen full-snapshot path."""
import json,re,subprocess,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from material_reference import material_reference
out=fp.output_dir()/'rigid-range';out.mkdir(parents=True,exist_ok=True)
history=material_reference(out,'af4a7c1cf7b28c8e486affd1e26bdc4244998ebe',lambda fixture:fixture,rigid=True)
executables={}
for name in ('control','current'):
 exe=out/(name+'.exe');executables[name]=exe
 headers=history.flags if name=='control' else ['-I'+str(out),*fp.test_include_flags()]
 command=[str(fp.zig()),'c++','-target',fp.zig_target(),'-O2','-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec','-Wno-return-type',*headers,str(fp.TESTS/'material_rigid_range_cpu.cpp'),'-luser32','-luuid','-o',str(exe)]
 fp.build_fixture(command)
fp.build_only_done()
records=[];reference=None
for turn,name in enumerate(('control','current','current','control')):
 r=subprocess.run([str(executables[name])],capture_output=True,text=True,timeout=120)
 (out/f'{turn}-{name}.log').write_text(r.stdout+r.stderr,encoding='utf-8');r.check_returncode()
 values=re.findall(r'^RANGE_RESULT.*$',r.stdout,re.M);assert len(values)==35
 if reference is None:reference=values
 else:assert values==reference
 results=re.findall(r'RANGE_CPU_PASS medianMs=([\d.]+) rewritten=(\d)',r.stdout);assert len(results)==2
 for ms,rewritten in results:
  records.append({'name':name,'rewritten':int(rewritten),'median_ms':float(ms)});print(name,rewritten,ms,flush=True)
(out/'validation.json').write_text(json.dumps({'pass':True,'reference':history.commit,'exact_cases':35,'records':records,'game_fps_measured':False},indent=2)+'\n')
