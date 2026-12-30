#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise Vulkan probe allocations, packing and upload decisions without a GPU."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
vk = fp.SRC / 'vklayer'


def section(name, start, end):
    source = (vk / name).read_text(encoding='utf-8')
    first = source.index(start)
    return source[first:source.index(end, first)] + '\n'


alloc = section('vklayer_device_state.inl', 'struct HostTarget {', 'struct HostTexture {')
alloc += section('effect_host.inl', 'bool hostImage(', 'bool hostWorld(')
alloc += section('probe_gi.inl', 'bool probeGiImage(', 'inline std::thread probeGiPackThread(')
alloc += section('probe_gi_upload.inl', 'void probeGiFreeImages(', 'void probeGiFree(')
(out / 'probe_image_alloc.inc').write_text(alloc, encoding='utf-8')
for case in ('images', 'upload'):
    exe = out / ('probe-' + case + ('.exe' if sys.platform == 'win32' else ''))
    fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                      '-I', out, '-I', vk, '-I', layer.headers(None), *fp.test_include_flags(),
                      fp.TESTS / f'vklayer_probe_{case}.cpp', '-o', exe])
    subprocess.run([str(exe)], check=True)
