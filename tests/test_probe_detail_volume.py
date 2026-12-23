# northlight-test: requires=zig,windows-exe
"""Verify covered GI cells, publication handoff and packed light history."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir()/'probe-detail-volume.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                *fp.test_include_flags(), str(Path(__file__).with_suffix('.cpp')),
                str(fp.src('world_gi.cpp')), '-o', str(exe)], env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True)
