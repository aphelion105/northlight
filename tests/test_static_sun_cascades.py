#!/usr/bin/env python3
# northlight-test: requires=zig
"""Native model test of src/vklayer/static_sun_cascades.h (D3D9 cascade layout and refresh cadence for the Vulkan layer sun). No game or GPU."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import os,subprocess,tempfile
HERE=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix='northlight-sun-cascades-',dir=fp.output_dir()) as tmp:
    compiler=[str(fp.zig()),'c++','-target','x86-windows-gnu'] if os.name=='nt' else ['clang++']
    exe=Path(tmp)/('test.exe' if os.name=='nt' else 'test')
    subprocess.run([*compiler,'-UNDEBUG','-std=c++17','-Wall','-Wextra','-Werror','-O2',*fp.test_include_flags(),'-I',str(HERE.parent/'src'/'vklayer'),
                    str(HERE/'test_static_sun_cascades.cpp'),str(HERE.parent/'src'/'gi'/'world_gi.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    print(subprocess.check_output([str(exe)],text=True),end='',flush=True)
print('PASS static sun cascades')
