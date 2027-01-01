#!/usr/bin/env python3
# northlight-test: requires=zig,client,vulkan-headers,glslang
"""Every shader record in the client's VulkanShaders/manifest.txt gets a Vulkan-layer draw class."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from vklayer_spell_fold_shaders import include_flags

manifest = Path(fp.client_root()) / 'VulkanShaders' / 'manifest.txt'
assert manifest.is_file(), f'{manifest} is missing: the x64 client with -vulkan shaders is required'
exe = fp.output_dir() / ('vklayer-manifest' + ('.exe' if sys.platform == 'win32' else ''))
flags = [str(fp.zig()), 'c++', '-std=c++23', '-O1', '-Wall', '-Wextra', '-Werror',
         '-I', fp.SRC / 'vklayer', '-I', fp.SRC / 'world', '-I', fp.SRC / 'gi', '-I', fp.SRC / 'core',
         '-I', fp.REPO / 'tideglass' / 'src', *fp.test_include_flags(), *include_flags()]
inflate = fp.output_dir() / 'vklayer-inflate.o'
fp.build_fixture([*flags, '-x', 'c++', '-c', fp.SRC / 'miniz' / 'miniz_tinfl.c', '-o', inflate])
fp.build_fixture([*flags, fp.TESTS / 'vklayer_logic.cpp', fp.src('world_gi.cpp'), inflate, '-o', exe])
result = subprocess.run([str(exe), str(manifest)], capture_output=True, text=True)
print(result.stdout, end='')
sys.exit(result.returncode)
