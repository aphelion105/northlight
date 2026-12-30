# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Planet/ring geometry submission against independently scaled GPU reference."""
from pathlib import Path
import os
import subprocess
import sys
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

out = fp.output_dir(); out.mkdir(parents=True, exist_ok=True)
exe = out/'sky-planets-gpu.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                *fp.include_flags(), str(fp.TESTS / 'sky_planets_gpu.cpp'), '-luser32', '-o', str(exe)])
backend = os.environ.get('NORTHLIGHT_TEST_D3D9', str(fp.client_root()/'renderer-backends/dxvk2/dxvk2_d3d9.dll'))
subprocess.run([str(exe), backend], cwd=out, check=True, timeout=60)
