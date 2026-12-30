# northlight-test: requires=zig
"""Exercise D3D11 timestamp ring recovery with deterministic GetData results."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
source = fp.src('d3d11_addon.cpp').read_text(encoding='utf-8')
start = source.index('struct ColorChainTimer {')
(out / 'color_chain_timer.inc').write_text(source[start:source.index('struct Frame {', start)], encoding='utf-8')
contact = fp.src('d3d11_contact.h').read_text(encoding='utf-8')
start = contact.index('inline bool pollWitness(')
(out / 'contact_witness.inc').write_text(contact[start:contact.index('struct FogHistory {', start)], encoding='utf-8')
exe = out / ('d3d11-gpu-timers.exe' if sys.platform == 'win32' else 'd3d11-gpu-timers')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
                  '-I', out, '-I', fp.SRC / 'd3d11', fp.TESTS / 'd3d11_gpu_timers.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=10)
