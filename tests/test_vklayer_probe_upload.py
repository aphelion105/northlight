#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the Vulkan probe packing thread and upload decisions without a GPU."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

exe = fp.output_dir() / ('probe-upload' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', fp.SRC / 'vklayer', '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_probe_upload.cpp', '-o', exe])
subprocess.run([str(exe)], check=True)
