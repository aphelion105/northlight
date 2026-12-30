#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan lens worker recovery and capability checks with deterministic region loaders."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / ('lens-region' + ('.exe' if sys.platform == 'win32' else ''))
code = fp.src('lens_weather_world.h').read_text(encoding='utf-8')
body = code[code.index('namespace nlvk {'):]
# Observe quiescence without changing the worker, clock or synchronization.
body = body.replace('class LensWeatherWorld {', 'class LensWeatherWorld { friend struct LensChecks;')
(out / 'lens_region_subject.inc').write_text(body, encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', fp.TESTS / 'vklayer_lens_region.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30, cwd=out)
