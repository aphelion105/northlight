#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Which actor draws join which lamp cube faces in the Vulkan layer (src/vklayer/lamp_actor_casters.h)."""
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out = fp.output_dir() / 'lamp-actor-casters'
out.mkdir(parents=True, exist_ok=True)
exe = out / 'lamp-actor-casters.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-O1', '-UNDEBUG', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-I', str(fp.SRC / 'vklayer'), *fp.test_include_flags(), str(fp.TESTS / 'test_lamp_actor_casters.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=30)
