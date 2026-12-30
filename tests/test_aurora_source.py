# northlight-test: requires=zig
"""Aurora directional source contract; no game or device."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
benchmark = '--benchmark-radiance' in sys.argv
target = 'x86_64-windows-gnu' if benchmark else 'x86-windows-gnu'
source = 'aurora_radiance_bench.cpp' if benchmark else 'test_aurora_source.cpp'
exe = out / ('aurora-bench.exe' if benchmark else 'aurora-source.exe')
subprocess.run([str(fp.zig()), 'c++', '-target', target, '-std=c++17',
                '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                str(fp.TESTS / source), '-o', str(exe)], env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True)
