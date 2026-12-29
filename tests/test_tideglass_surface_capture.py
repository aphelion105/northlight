# northlight-test: requires=windows-exe,zig
"""Check bounded mover packing and deferred capture transactions with a failing draw."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
src = fp.REPO / 'tideglass/src'
# Compile the production method against a tiny device double. No hardware or driver fault injection.
code = (src / 'render/renderer_slime_lava.cpp').read_text()
start = code.index('bool Renderer::CaptureAndUndoSurface(')
(out / 'capture_method.inl').write_text(code[start:code.index('\n}', start) + 2])
exe = out / 'capture-test.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                  '-DNOMINMAX', '-I', str(src), '-I', str(out), str(Path(__file__).with_suffix('.cpp')),
                  '-luser32', '-o', str(exe)])
subprocess.run([exe], cwd=out, check=True, timeout=30)

# A delayed zero-pixel query can coincide with a newly visible surface.
# It still needs a draw, but must never read the previous frame's shoreline.
lava = code.split('bool Renderer::CompositeDeferredLava(', 1)[1].split('\n}', 1)[0]
shader = (fp.REPO / 'tideglass/shaders/lava_ps.hlsl').read_text(encoding='utf-8')
assert 'm_lava.hidden ? nullptr : m_lava.halo' in lava, 'hidden lava binds a stale halo'
assert 'cLiquidOptions.w' in shader, 'missing invalid-halo guard'
