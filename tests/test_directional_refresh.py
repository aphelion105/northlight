#!/usr/bin/env python3
# northlight-test: requires=zig
"""Directional refresh decision (directional_refresh.h): native model test (clang++, plain and
ASan/UBSan) plus a wiring audit that the D3D9 directional pass calls it and no longer
computes the interval, pull or action itself. No game or GPU."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import os,subprocess,tempfile
HERE=Path(__file__).resolve().parent
pas=fp.src('world_directional_pass.inl').read_text()
checks={}
checks['pass includes nothing new but calls decide']='NorthlightDirectionalRefresh::decide(' in pas and 'NorthlightDirectionalRefresh::sliceBanded(' in pas
checks['pass no longer computes interval, pull or action']=all(x not in pas for x in ('NorthlightQuality::pullFar(','NorthlightQuality::cascadeAction(','NorthlightFrameParityClock::farShadowBoundary(','NorthlightStaticSlices::sliceable('))
h=fp.src('directional_refresh.h').read_text()
checks['header reuses the shared decisions']=all(x in h for x in ('NorthlightQuality::cascadeAction(','NorthlightQuality::pullFar(','NorthlightFrameParityClock::farShadowBoundary(','NorthlightStaticSlices::sliceable(')) and 'IDirect3D' not in h
for name,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(checks.values())
with tempfile.TemporaryDirectory(prefix='northlight-refresh-',dir=fp.output_dir()) as tmp:
    compiler=[str(fp.zig()),'c++','-target','x86-windows-gnu'] if os.name=='nt' else ['clang++']
    variants=[('O2',['-O2'])] if os.name=='nt' else [('O2',['-O2']),('asan',['-O1','-g','-fsanitize=address,undefined'])]
    for label,flags in variants:
        exe=Path(tmp)/('test-'+label+('.exe' if os.name=='nt' else ''))
        subprocess.run([*compiler,'-UNDEBUG','-std=c++17','-Wall','-Wextra','-Werror',*flags,*fp.test_include_flags(),str(HERE/'test_directional_refresh.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
        print(label,subprocess.check_output([str(exe)],text=True),end='',flush=True)
print('PASS directional refresh decision')
