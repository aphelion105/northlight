# northlight-test: requires=windows-exe,zig
"""Exercise the shared x86 GI window, allocation diagnostics and DXVK target gate."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
exe = out / 'x86-window.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                '-O2', '-UNDEBUG', '-DNORTHLIGHT_MEMMAP_SITES=1', *fp.test_include_flags(),
                str(fp.TESTS / 'test_x86_memory_window.cpp'), str(fp.src('memmap_cpp_sites.cpp')),
                '-o', str(exe)], check=True, env=fp.zig_env())
subprocess.run([str(exe)], check=True, timeout=90)
