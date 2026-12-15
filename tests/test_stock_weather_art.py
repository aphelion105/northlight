#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Stock rain, snow and mist art identity and the D3D9 rain blend rewrite shared by the D3D11 and Vulkan backends."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out=fp.output_dir();out.mkdir(parents=True,exist_ok=True)
for opt in ('0','2'):
    exe=out/('stock-weather-art-O'+opt+'.exe')
    subprocess.run([str(fp.zig()),'c++','-target','x86-windows-gnu','-std=c++17','-O'+opt,'-UNDEBUG','-Wall','-Wextra','-Werror',*fp.test_include_flags(),str(fp.TESTS/'test_stock_weather_art.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    subprocess.run([str(exe)],check=True)
