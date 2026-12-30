# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Render a dry and wet land-only frame through the built cooperative D3D9 core."""
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
core = fp.out() / ('tideglass-x64' if fp.test_arch() == 'x64' else 'tideglass') / 'water-core.dll'
if not core.is_file():
    raise SystemExit(f'Build the {fp.test_arch()} Tideglass combo first: missing {core}')
runtime = Path(os.environ.get('NORTHLIGHT_TEST_BACKEND_ROOT', fp.client_root() / 'renderer-backends'))
# This fixture already requires a built cooperative core. Check that the real
# DLL negotiates every supported frame size before exercising its new fields.
startup = out / 'host-startup.exe'
scratch = out / 'startup'
scratch.mkdir()
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                  '-I', str(fp.REPO / 'tideglass/src'), str(fp.TESTS / 'test_tideglass_host_startup.cpp'), '-o', str(startup)])
subprocess.run([startup, scratch, core, fp.system_d3d9()], cwd=out, check=True, timeout=60)
source = out / 'puddles-oracle.cpp'
support = (fp.TESTS / 'shadow_transition_gpu.cpp').read_text().split('int main(int argc,')[0]
source.write_text(support + Path(__file__).with_suffix('.cpp').read_text())
exe = out / 'puddles-oracle.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                  *fp.test_include_flags(), '-I', str(fp.REPO / 'tideglass/src'), str(source),
                  str(fp.src('world_gi.cpp')), '-luser32', '-o', str(exe)])
settings = out / 'water.ini'
settings.write_text('[Water]\nEnable=1\nPuddles=1\nReflectionScenery=0\n')
submerged = out / 'underwater.ini'
submerged.write_text('[Water]\nEnable=1\nPuddles=1\nUnderwater=1\nSharedUnderwaterFoam=1\nReflectionScenery=0\nAnimationSeconds=2.75\nCaustics=4\n')
legacy = out / 'legacy-underwater.ini'
legacy.write_text(submerged.read_text().replace('SharedUnderwaterFoam=1', 'SharedUnderwaterFoam=0'))
for backend in (fp.system_d3d9(), runtime/'dxvk/dxvk_d3d9.dll', runtime/'dxvk2/dxvk2_d3d9.dll'):
    subprocess.run([exe, backend.resolve(), core, settings, submerged, legacy], cwd=out, check=True, timeout=120,
                   env={**os.environ, 'DXVK_LOG_PATH': str(out), 'DISABLE_VULKAN_OBS_CAPTURE': '1'})
