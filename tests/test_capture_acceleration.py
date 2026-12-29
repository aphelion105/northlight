# northlight-test: requires=windows-exe,zig timing prebuild
"""Exact subdivision GPU leases and same-draw range-bank handoff; optional frozen-header A/B."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tarfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

p=argparse.ArgumentParser(__doc__);p.add_argument('--baseline-ref');p.add_argument('--pairs',type=int,default=7);args=p.parse_args()
out=fp.output_dir()/'capture-acceleration';out.mkdir(parents=True,exist_ok=True)
sha=lambda path:hashlib.sha256(path.read_bytes()).hexdigest()
watched=[*fp.SRC.rglob('*.h'),*fp.SRC.rglob('*.inl'),Path(__file__),fp.TESTS/'capture_acceleration.cpp',fp.TESTS/'displacement_state_reuse.cpp',fp.TESTS/'displacement_subdivision.cpp',fp.TESTS/'test_replay_capture_constants.cpp']
inputs={str(f):sha(f) for f in watched};variants=[('current',None)];executables={};runs=[]
if args.baseline_ref:
    revision=subprocess.check_output(['git','rev-parse','--verify','--end-of-options',args.baseline_ref+'^{tree}'],cwd=fp.REPO,text=True).strip()
    frozen=out/'baseline'/revision
    frozen.mkdir(parents=True,exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(subprocess.check_output(['git','archive',revision,'src'],cwd=fp.REPO))) as archive:
        for member in archive:
            if member.isfile() and Path(member.name).suffix in ('.h','.inl'):(frozen/Path(member.name).name).write_bytes(archive.extractfile(member).read())
    variants.insert(0,('baseline',frozen))
constant_exes={}
for name,folder in variants:
    for opt in (['O2','O0'] if name=='current' else ['O2']):
        exe=out/(name+'-'+opt+'.exe');cmd=[str(fp.zig()),'c++','-target','x86-windows-gnu','-'+opt,'-UNDEBUG','-std=c++17','-Wno-microsoft-exception-spec']
        if folder:cmd+=['-I',str(folder)]
        if folder is None or 'constantBankTransfers' in (folder/'auto_displacement_renderer.h').read_text():
            cmd+=['-DNORTHLIGHT_CAPTURE_ACCELERATION=1']
        cmd+=[*fp.test_include_flags(),str(fp.TESTS/'capture_acceleration.cpp'),'-luser32','-luuid','-o',str(exe)]
        executables[name,opt]=fp.build_fixture(cmd,log=out/(exe.stem+'-build.log'),timeout=300)
        if name=='current':
            constants=out/('replay-constants-'+opt+'.exe')
            constant_exes[opt]=fp.build_fixture([fp.zig(),'c++','-target','x86-windows-gnu','-'+opt,'-UNDEBUG','-std=c++17',
                                                *fp.test_include_flags(),fp.TESTS/'test_replay_capture_constants.cpp','-o',constants])
fp.build_only_done()
for (name,opt),exe in executables.items():
    r=subprocess.run([str(exe)],text=True,capture_output=True,timeout=120)
    (out/(exe.stem+'.log')).write_text(r.stdout+r.stderr)
    print(name,opt,r.stdout+r.stderr,flush=True)
    r.check_returncode()
    if name=='current':
        subprocess.run([str(constant_exes[opt])],check=True)
summary={}
if args.baseline_ref:
    for pair in range(args.pairs+1):
        for name in (['baseline','current'] if pair%2==0 else ['current','baseline']):
            result=subprocess.check_output([str(executables[name,'O2']),'--benchmark'],text=True,timeout=180)
            for line in result.splitlines():
                if line.startswith('CAPTURE_ACCEL '):runs.append({**dict(re.findall(r'(\w+)=([^\s]+)',line)),'name':name,'pair':pair-1})
    for stage in ['subdivision','constants']:
        rows=[r for r in runs if r['stage']==stage and r['pair']>=0];assert len({r['digest'] for r in rows})==1
        values={name:statistics.median(float(r['cpuMs']) for r in rows if r['name']==name) for name in ['baseline','current']}
        summary[stage]={**values,'speedup':values['baseline']/values['current']}
assert all(sha(Path(path))==value for path,value in inputs.items()),'Inputs changed during run'
(out/'validation.json').write_text(json.dumps({'pass':True,'inputs':inputs,'baseline_ref':args.baseline_ref,'runs':runs,'summary':summary,'scope':'CPU subdivision and material constant handoff on synthetic geometry. Each revision uses its available production path, including range-bank ownership transfer on revisions that support it.'},indent=2)+'\n')
print(json.dumps(summary,indent=2))
