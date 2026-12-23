#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,windows-exe,reshade-sdk
"""Compile the native D3D11 host and verify image readback, state restoration and resize."""
from pathlib import Path
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

subprocess.run([sys.executable, fp.REPO / 'scripts/build_d3d11.py', '--out', fp.output_dir(), '--gpu-test'], check=True)
