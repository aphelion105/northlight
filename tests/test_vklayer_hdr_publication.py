#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Vulkan HDR presentation and exposure publication with deterministic swapchain outcomes."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
import build_vulkan_layer as layer


def section(name, start, end=None):
    source = fp.src(name).read_text(encoding='utf-8')
    first = source.index(start)
    return source[first:source.index(end, first) if end else None]


out = fp.output_dir()
(out / 'hdr_publication_state.inc').write_text('\n'.join([
    section('hdr_wsi_state.inl', 'struct HdrWsiTimer {', 'bool hdrColorSpaceAvailable('),
    section('vk_layer_northlight.cpp', 'struct StockHdrImages {', 'struct Device {'),
]), encoding='utf-8')
(out / 'hdr_publication_paths.inc').write_text('\n'.join([
    section('stock_hdr_world.inl', 'void stockHdrPresentEnded(', 'void stockHdrFree('),
    section('hdr_wsi.inl', 'VkResult hdrWsiWait('),
]), encoding='utf-8')
exe = out / ('hdr-publication' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), fp.TESTS / 'vklayer_hdr_publication.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
