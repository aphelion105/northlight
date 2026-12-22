#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""Vulkan layer effects with VK_EXT_extended_dynamic_state: each case matches the fixed depth state reference.
Runs the dynamic depth cases of test_vklayer_gpu.py in their own output directory."""
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

env = dict(os.environ, NORTHLIGHT_TEST_DYNAMIC_DEPTH='1', NORTHLIGHT_TEST_OUTPUT_DIR=str(fp.output_dir()))
sys.exit(subprocess.run([sys.executable, str(fp.TESTS / 'test_vklayer_gpu.py')], env=env).returncode)
