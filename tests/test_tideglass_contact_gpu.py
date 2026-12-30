# northlight-test: requires=windows-gpu,zig,d3d9
"""Exercise the shipped SM3 contact and ripple programs with invalid samples."""
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
source = out / 'contact-oracle.cpp'
support = (fp.TESTS / 'shadow_transition_gpu.cpp').read_text().split('int main(int argc,')[0]
source.write_text(support + Path(__file__).with_suffix('.cpp').read_text())
exe = out / 'contact-oracle.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                  *fp.test_include_flags(), str(source), str(fp.src('world_gi.cpp')), '-luser32', '-o', str(exe)])
for name in ('ps_contact', 'ps_ripple', 'ps_slime_capture'):
    text = (fp.REPO / 'tideglass/generated' / (name + '.h')).read_text()
    words = [int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', text)]
    (out / (name + '.bin')).write_bytes(struct.pack(f'<{len(words)}I', *words))
subprocess.run([exe, fp.system_d3d9()], cwd=out, check=True, timeout=60)
