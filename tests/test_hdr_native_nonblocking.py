#!/usr/bin/env python3
# northlight-test: requires=zig
"""Check native CPU presentation with a deterministic D3D9/DXGI driver."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
source = fp.src('hdr_output_native.h').read_text(encoding='utf-8')
begin = source.index('    HRESULT transferCpu(bool immediate){')
end = source.index('\n};', begin)
(out / 'hdr_native_methods.inc').write_text(source[begin:end], encoding='utf-8')
exe = out / ('hdr-native-nonblocking' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, *fp.test_include_flags(), fp.TESTS / 'hdr_native_nonblocking.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
