# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Exercise indoor reflection and late model depth with the shipped water programs."""
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts import tideglass_source

out = fp.output_dir()
manifest = tideglass_source.verify()
for name in ('ps_reflection_scenery', 'ps_water', 'ps_water_fine', 'ps_water_moments', 'ps_water_moments_fine'):
    header = (tideglass_source.ROOT/'generated'/f'{name}.h').read_text()
    words = [int(value, 16) for value in re.findall(r'0x[0-9A-Fa-f]+', header)]
    data = struct.pack(f'<{len(words)}I', *words)
    assert hashlib.sha256(data).hexdigest() == manifest['shaders'][name]['sha256']
    (out/f'{name}.bin').write_bytes(data)

source = out/'indoor-oracle.cpp'
support = (fp.TESTS/'shadow_transition_gpu.cpp').read_text().split('int main(int argc,')[0]
source.write_text(support+Path(__file__).with_suffix('.cpp').read_text())
exe = out/'indoor-oracle.exe'
water = tideglass_source.ROOT
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                  *fp.test_include_flags(), '-I', str(water/'src'), '-I', str(water/'generated'),
                  '-I', str(water/'integrations'), str(source), str(fp.src('world_gi.cpp')),
                  str(water/'src/surface_depth.cpp'), str(water/'src/screen_pass.cpp'), '-luser32', '-o', str(exe)])
runtime = Path(os.environ.get('NORTHLIGHT_TEST_BACKEND_ROOT', fp.client_root()/'renderer-backends'))
system = 'SysWOW64' if fp.test_arch() == 'x86' else 'System32'
for backend in (Path(os.environ['WINDIR'])/system/'d3d9.dll', runtime/'dxvk/dxvk_d3d9.dll',
                runtime/'dxvk2/dxvk2_d3d9.dll'):
    subprocess.run([str(exe), str(backend.resolve()), str(out)], cwd=out, check=True, timeout=120,
                   env={**os.environ, 'DXVK_LOG_PATH': str(out), 'DISABLE_VULKAN_OBS_CAPTURE': '1'})
