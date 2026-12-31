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
# Only the clock is synthetic. Run the real panel and WSI boundaries with
# independently controlled delays, including the branch that skips conversion.
clock = fp.src('frame_pacing.h').read_text(encoding='utf-8')
start = clock.index('static uint64_t nowNs(){')
end = clock.index('\n    }', start)
(out / 'hdr_pacing_clock.inc').write_text(clock[:start] + 'static uint64_t nowNs(){return fakeNs;' + clock[end:],
                                         encoding='utf-8')
(out / 'hdr_publication_state.inc').write_text('\n'.join([
    section('settings_overlay.inl', 'constexpr uint64_t OverlayWaitNs=', 'void overlayDisable('),
    section('hdr_wsi_state.inl', 'struct HdrWsiTimer {', 'bool hdrColorSpaceAvailable('),
    section('vk_layer_northlight.cpp', 'struct StockHdrImages {', 'struct RestartPipeline {'),
]), encoding='utf-8')
(out / 'hdr_publication_paths.inc').write_text('\n'.join([
    section('stock_hdr_world.inl', 'void stockHdrPresentEnded(', 'void stockHdrFree('),
    section('hdr_wsi.inl', 'VkResult hdrWsiWait('),
    section('settings_overlay.inl', 'bool overlayFrameBegin(', '// ---- host callbacks'),
    section('settings_overlay.inl', 'VkResult overlayPresent(', '#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE'),
]), encoding='utf-8')
(out / 'hdr_dispatch.inc').write_text(
    section('vk_layer_northlight.cpp', 'const VkResult result=presentBatch(*info,',
            '},[&](VkSwapchainKHR chain,VkResult presented)').split('batch){', 1)[1], encoding='utf-8')
exe = out / ('hdr-publication' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), '-I', fp.SRC / 'core', *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_hdr_publication.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
