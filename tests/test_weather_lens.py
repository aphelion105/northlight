#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Bounded coalescence, snow/water transfer, thermal occlusion and sparse geometry."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out=fp.output_dir();out.mkdir(parents=True,exist_ok=True)
targets=[('x86','0'),('x86','2')]
if sys.maxsize>2**32:
    targets.append(('x86_64','2'))
for arch,opt in targets:
    exe=out/f'weather-lens-{arch}-O{opt}.exe'
    subprocess.run([str(fp.zig()),'c++','-target',arch+'-windows-gnu','-std=c++17','-O'+opt,'-UNDEBUG','-Wall','-Wextra','-Werror',*fp.test_include_flags(),str(fp.TESTS/'test_weather_lens.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    subprocess.run([str(exe)],check=True)
