#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise x64 camera layout discovery, type checks and frame reads.

Pass one or more WowClient64.exe paths to check their camera, D3D, Vulkan and
sky layouts offline using the production resolver.
Pass --stock-precipitation followed by the verified stock client path to also
require its exact weather and native renderer frame proofs.
Pass --stock-frame followed by a client path to require only the native
renderer frame proofs (the spell fog consumer's frame serial).
"""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / 'vklayer-frame-state.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                '-I', str(fp.SRC / 'vklayer'), str(fp.TESTS / 'vklayer_frame_state.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe), *sys.argv[1:]], capture_output=True, text=True, timeout=60)
print(result.stdout, end='')
sys.exit(result.returncode)
