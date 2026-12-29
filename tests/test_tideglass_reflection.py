#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise Tideglass reflection ownership and rendering with a recording D3D9 device."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

root = fp.REPO / 'tideglass'
src = root / 'src'
exe = fp.output_dir() / 'tideglass-reflection.exe'
command = [fp.zig(), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17',
           '-O2', '-UNDEBUG', '-fno-access-control', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
           '-I', src, '-I', root / 'generated',
           fp.TESTS / 'test_tideglass_reflection.cpp', fp.TESTS / 'tideglass_recording_device.cpp',
           src / 'reflection/owned_reflection.cpp', src / 'reflection/owned_world_gpu.cpp',
           src / 'reflection/reflection_capture.cpp', src / 'reflection/owned_scene_renderer.cpp',
           src / 'world/world_model.cpp', '-o', exe]
subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=30)
