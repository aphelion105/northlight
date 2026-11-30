#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""The Vulkan layer's frame state (src/vklayer/frame_state.h, groundwork G1) over the backend-neutral x64
readers (src/world/world_context_x64_image.h): the Vulkan Gx device found in synthetic client code, and the
camera, view, sky and map read from a fake client memory. See tests/vklayer_frame_state.cpp."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / 'vklayer-frame-state.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                '-I', str(fp.SRC / 'vklayer'), str(fp.TESTS / 'vklayer_frame_state.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
print(result.stdout, end='')
sys.exit(result.returncode)
