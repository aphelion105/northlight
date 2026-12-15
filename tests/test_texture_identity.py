#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Shared texture identity: mip pick, FNV-1a64 hash, BGRA/RGBA order, BC blocks."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from build_d3d11_menu_weather import sample_filter, sample_key
out=fp.output_dir();out.mkdir(parents=True,exist_ok=True)
keys=[]
for fmt in (0x31545844,0x33545844,0x35545844,21):
    rows=128 if fmt==21 else 32
    pitch=256 if fmt==0x31545844 else 512
    keys.append(sample_key(bytes((i*37+5)&255 for i in range(rows*pitch)),fmt,128,128))
(out/'texture_sample_filter.inl').write_text('\n'.join(sample_filter(keys))+'\n',encoding='ascii',newline='\n')
for opt in ('0','2'):
    exe=out/('weather-lens-O'+opt+'.exe')
    subprocess.run([str(fp.zig()),'c++','-target','x86-windows-gnu','-std=c++17','-O'+opt,'-UNDEBUG','-Wall','-Wextra','-Werror','-I',str(out),*fp.test_include_flags(),str(fp.TESTS/'test_texture_identity.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    subprocess.run([str(exe)],check=True)
