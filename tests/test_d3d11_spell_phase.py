# northlight-test: requires=windows-exe,zig
"""Verify early M2 spell phase detection, optionally against a stock x64 client PE."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / 'd3d11-spell-phase.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1',
                '-UNDEBUG', '-Wall', '-Wextra', '-Werror', '-I', fp.SRC/'d3d11',
                fp.TESTS/'d3d11_spell_phase.cpp', '-o', exe], env=fp.zig_env(), check=True)
subprocess.run([exe, *sys.argv[1:]], check=True, timeout=30)
