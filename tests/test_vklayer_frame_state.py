#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise x64 camera layout discovery, type checks and frame reads.

Pass WowClient64.exe paths to require camera, device, sky, cloud, native
shadow, precipitation and renderer frame discovery on every mapped image.
--stock-precipitation retains the single-client spelling. --stock-frame
requires only frame discovery in addition to the basic world checks.
"""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from x64_client_inputs import client_inputs

clients = client_inputs(sys.argv[1:])

exe = fp.output_dir() / 'vklayer-frame-state.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++23', '-O1', '-municode', '-Wall', '-Wextra', '-Werror',
                '-I', str(fp.SRC / 'vklayer'), '-I', str(fp.SRC / 'core'), str(fp.TESTS / 'vklayer_frame_state.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
result = subprocess.run([str(exe), *clients], capture_output=True, text=True, timeout=60 + 10 * len(clients))
print(result.stdout, end='')
sys.exit(result.returncode)
