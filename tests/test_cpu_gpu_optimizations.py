#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Deterministic CPU state/geometry oracle for the 40 CPU + 40 GPU follow-up."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from historical_headers import HistoricalHeaders

parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--baseline',type=Path,help='saved repository tree before this optimization wave')
parser.add_argument('--record-reference',action='store_true',help='record baseline digests after comparison')
parser.add_argument('--reference-revision', help='Git revision to check against --baseline when recording')
args=parser.parse_args()
fixture=fp.TESTS/'fixtures/cpu-gpu-20261103-cpu.json'
expected=json.loads(fixture.read_text())
out=fp.output_dir()
arch=fp.test_arch()
if args.record_reference and not args.baseline:
    parser.error('--record-reference requires an independent --baseline')
if args.reference_revision and not args.record_reference:
    parser.error('--reference-revision requires --record-reference')
original=HistoricalHeaders(out,expected['original_commit'])
reference=expected['reference'][arch]
control=HistoricalHeaders(out,args.reference_revision or reference['commit'])


def snapshot(label, mode, flags):
    exe=out/('cpu-gpu-'+label+mode+'.exe')
    path=exe.with_suffix('.bin')
    subprocess.run([str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17',mode,'-UNDEBUG',
                    '-Wall','-Wextra','-Werror',*flags,str(fp.TESTS/'cpu_gpu_optimizations.cpp'),'-o',str(exe)],
                   env=fp.zig_env(),check=True)
    log=subprocess.check_output([str(exe),str(path)],text=True,timeout=60)
    data=path.read_bytes()
    starts=[line.split() for line in log.splitlines() if line.startswith('SECTION ')]
    names=[name for _,name,_ in starts]
    assert names==['positions','replay','probes','triangles','dither','weather','merges','scissor']
    offsets=[int(offset) for _,_,offset in starts]+[len(data)]
    assert offsets[0]==0 and all(i<j for i,j in zip(offsets,offsets[1:]))
    sections={name:memoryview(data)[i:j] for name,i,j in zip(names,offsets,offsets[1:])}
    return hashlib.sha256(data).hexdigest(),sections


runs=[]
for mode in ['-O0','-O2']:
    # Rebuild the original oracle, including its unchanged 2026-11 x86 hashes.
    old,previous=snapshot('original',mode,original.flags)
    assert old==(expected[mode] if arch=='x86' else expected['original_x64']), (arch,mode,old)
    digest,frozen=snapshot('control',mode,control.flags)
    actual,current=snapshot('current',mode,fp.include_flags())
    assert current==frozen and actual==digest, (arch,mode,actual,control.commit,digest)
    # Rain flow and merge fades (#122), and empty projected light culling
    # (0e335af2), changed three sections. All five others must match byte for byte.
    changed={key for key in previous if previous[key]!=current[key]}
    assert changed=={'weather','merges','scissor'}, (arch,mode,changed)
    if args.baseline:
        flags=['-I'+str(args.baseline/d.relative_to(fp.REPO)) for d in fp.SRC_DIRS]
        baseline,sections=snapshot('baseline',mode,flags)
        assert current==sections and actual==baseline, (arch,mode,actual,baseline)
        if args.record_reference:
            reference['commit']=control.commit
            reference[mode]=baseline
    # Includes all changed sections, independently frozen before this refresh.
    oracle=reference[mode]
    assert actual==oracle, (arch,mode,actual,oracle)
    runs.append(dict(arch=arch,mode=mode,original=old,control=control.commit,sha256=actual,changed=sorted(changed),status='PASS'))
assert runs[0]['sha256']==runs[1]['sha256']
checks=[]
for name in ['test_probe_activation.cpp','test_probe_blend.cpp','test_probe_pool_dispatch.cpp','test_streaming_retirement.cpp',
             'cpu_retirement_wake.cpp','test_static_shadow_dedup.cpp','test_material_byte_ops.cpp','test_replay_bounds_schedule.cpp',
             'position_bounds.cpp','test_light_scissor_pairs.cpp','test_local_light_scissor.cpp']:
    exe=out/('cpu-check-'+str(len(checks))+'.exe')
    extra=[str(fp.src('static_shadow_scene.cpp')),str(fp.src('world_gi.cpp'))] if name=='test_static_shadow_dedup.cpp' else []
    subprocess.run([str(fp.zig()),'c++','-target',fp.zig_target(),'-std=c++17','-O2','-UNDEBUG','-Wall','-Wextra',
                    '-Wno-microsoft-exception-spec',*fp.test_include_flags(),str(fp.TESTS/name),*extra,'-luser32','-o',str(exe)],env=fp.zig_env(),check=True)
    result=subprocess.run([str(exe)],capture_output=True,text=True,timeout=120)
    (out/(Path(name).stem+'.log')).write_text(result.stdout+result.stderr)
    print(result.stdout.strip(),flush=True);result.check_returncode();checks.append(name)
if args.record_reference:
    fixture.parent.mkdir(exist_ok=True)
    fixture.write_bytes((json.dumps(expected,indent=2)+'\n').encode('utf-8'))
(out/'validation.json').write_text(json.dumps({'exact':runs,'checks':checks},indent=2)+'\n')
print('PASS exact baseline/current CPU state, geometry, and dither; '+str(out/'validation.json'))
