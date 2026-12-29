# northlight-test: requires=zig
"""Transactional INI persistence and bounded settings transport, without running the game."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

with tempfile.TemporaryDirectory(prefix='northlight-settings-') as tmp:
    exe = Path(tmp) / 'settings.exe'
    flags = ['-std=c++23', '-O2', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
             str(Path(__file__).with_suffix('.cpp')), '-o', str(exe)]
    if os.name == 'nt':
        fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), *flags])
    else:
        subprocess.run(['clang++', *flags], check=True)
    subprocess.run([str(exe), str(Path(tmp) / 'config'), str(Path(__file__).resolve().parents[1] / 'client-config')], check=True)
