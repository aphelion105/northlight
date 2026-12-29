#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the Vulkan blob filter across devices and recordings using a CPU dispatch."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
source = fp.src('vk_layer_northlight.cpp').read_text(encoding='utf-8')
start = source.index('void initShadowHandoff(Device* dev){')
(out / 'shadow_settings.inc').write_text(source[start:source.index('void logAoSettings()', start)], encoding='utf-8')
exe = out / ('blob-lifetime' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None),
                  *fp.test_include_flags(), Path(__file__).with_name('vklayer_blob_lifetime.cpp'), '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
