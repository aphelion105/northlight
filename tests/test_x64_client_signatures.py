#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Check x64 D3D9 layout proofs. Optional WowClient64.exe arguments are mapped as data only."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from x64_client_inputs import client_inputs

clients = client_inputs(sys.argv[1:])

exe = fp.output_dir() / 'x64-client-signatures.exe'
command = [fp.zig(), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
           '-Wall', '-Wextra', '-Werror', '-municode', *fp.test_include_flags(),
           fp.TESTS / 'test_x64_client_signatures.cpp', '-o', exe]
subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True)
subprocess.run([str(exe), *clients], check=True, timeout=90 + 10 * len(clients))
