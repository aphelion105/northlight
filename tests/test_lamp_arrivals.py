#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Lamp brightness on arrival and nonblocking caster loads across map changes."""
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out = fp.output_dir() / 'lamp-arrivals'
out.mkdir(parents=True, exist_ok=True)
exe = out / 'lamp-arrivals.exe'
# Run the recording path's completed-load handling with a counting upload stub.
loader = fp.src('catalogue_point_shadow.inl').read_text()
start = loader.index('    auto poll=')
(out / 'lamp_ready.inc').write_text(loader[start:loader.index('    poll();', start)])
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-O1', '-UNDEBUG', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-I', str(out), '-I', str(fp.SRC / 'vklayer'), *fp.test_include_flags(), str(fp.TESTS / 'test_lamp_arrivals.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=30)
