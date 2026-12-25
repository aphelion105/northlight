# northlight-test: requires=windows-exe,zig
"""Check the ground and liquid height field shared by the D3D11 addon and the Vulkan layer."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
cc = [fp.zig(), 'cc', '-target', 'x86_64-windows-gnu', '-O2']
cxx = [fp.zig(), 'c++', '-target', 'x86_64-windows-gnu', '-O2', '-UNDEBUG', '-std=c++17']
includes = [f'-I{folder}' for folder in (fp.SRC / 'water', fp.SRC / 'd3d11', fp.REPO / 'tideglass/src')]
tinfl, exe = out / 'tinfl.obj', out / 'ground-field.exe'
for command in ([*cc, '-c', fp.src('miniz_tinfl.c'), '-o', tinfl],
                [*cxx, *includes, *fp.test_include_flags(), fp.TESTS / 'tideglass_ground_field.cpp',
                 fp.REPO / 'tideglass/src/client/ground.cpp', fp.src('world_gi.cpp'), tinfl, '-o', exe],
                [exe]):
    subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True, timeout=600)
