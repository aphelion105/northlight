#!/usr/bin/env python3
# northlight-test: requires=zig
"""GIProbeAhead centre and probe atlas texture shapes (src/gi/probe_centre.h, probe_atlas_layout.h): native model
test, plus a wiring audit that the D3D9 renderer and atlas use the shared helpers. No game or GPU."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from source_units import source_text
import os,subprocess,tempfile
HERE=Path(__file__).resolve().parent
w=source_text(fp.src('world_renderer.h'))
atlas=fp.src('world_probe_atlas.h').read_text()
checks={'renderer centres the probe window through probeCentre':'NorthlightGI::probeCentre(' in w and 'giProbeAhead){const V view' not in w,
        'D3D9 atlas takes its channel heights from the shared layout':'NorthlightGI::probeChannelHeight(n,i,Layers)' in atlas and 'i==3?n*6:n' not in atlas}
for name,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(checks.values())
with tempfile.TemporaryDirectory(prefix='northlight-probe-centre-',dir=fp.output_dir()) as tmp:
    compiler=[str(fp.zig()),'c++','-target','x86-windows-gnu'] if os.name=='nt' else ['clang++']
    exe=Path(tmp)/('test'+('.exe' if os.name=='nt' else ''))
    subprocess.run([*compiler,'-UNDEBUG','-std=c++17','-Wall','-Wextra','-Werror','-O2',*fp.test_include_flags(),str(HERE/'test_probe_centre.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    print(subprocess.check_output([str(exe)],text=True),end='',flush=True)
print('PASS probe centre and atlas layout')
