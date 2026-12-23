# northlight-test: requires=windows-exe,zig
"""Verify Tideglass terrain texture admission and face extraction on the x86 target."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / 'tideglass-texture-blp.exe'
cmd = [fp.zig(), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
       '-I', fp.REPO / 'tideglass/src', fp.TESTS / 'test_tideglass_texture_blp.cpp',
       fp.REPO / 'tideglass/src/world/world_texture.cpp', '-o', exe]
fp.build_fixture(cmd, log=fp.output_dir() / 'compile.log', timeout=180)
subprocess.run([str(exe)], check=True, timeout=30)
