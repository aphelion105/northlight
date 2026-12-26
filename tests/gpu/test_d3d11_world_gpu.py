#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,windows-exe,reshade-sdk
"""Compile the native D3D11 host and verify image readback, state restoration and resize."""
from pathlib import Path
import shutil
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

sys.path.insert(0, str(fp.SCRIPTS))
import build_d3d11  # noqa: E402

env = build_d3d11.environment()
out = fp.output_dir()
# CMake still checks external SDK header and tool dependencies on every run.
# Keep CMake's absolute paths and cached tool choices local to one configuration.
configuration = ['d3d11', sys.executable, *(env.get(key) for key in (
    'RESHADE_INCLUDE', 'NORTHLIGHT_CMAKE', 'VCToolsInstallDir', 'WindowsSdkDir',
    'WindowsSDKVersion', 'INCLUDE', 'LIB', 'CL', '_CL_', 'LINK', 'Path', 'PATH'))]
with fp.fixture_workspace(configuration) as build:
    subprocess.run([sys.executable, fp.SCRIPTS / 'build_d3d11.py', '--out', build, '--gpu-test'],
                   env=env, check=True)
    if build != out:
        for name in ('NorthlightD3D11.addon64', 'd3d11_contact_gpu.exe'):
            shutil.copy2(build / name, out / name)
