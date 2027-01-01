#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the Vulkan world composite with a failing CPU draw recorder."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(name, start, end=None):
    source = fp.src(name).read_text(encoding='utf-8')
    begin = source.index(start)
    return source[begin:source.index(end, begin) if end else None]


out = fp.output_dir()
(out / 'world_composite_state.inc').write_text('\n'.join([
    section('vklayer_device_state.inl', 'constexpr uint32_t HostTextures=', 'constexpr VkDeviceSize RegsBytes='),
    section('vklayer_device_state.inl', 'struct HostTarget {', 'struct HostImmutableTexture {'),
    section('vklayer_device_state.inl', 'struct HostPass {', 'struct HostCompute {'),
    section('effect_host.inl', 'struct HostDrawState {', '// Resolves every resource'),
    'struct HostFrame { VkImageView depth=1,depthStencil=2; };',
    section('world_lighting.inl', 'struct WorldLightingFrame {', 'const HostTarget* worldLightingTexel('),
    section('receiver_marks_state.h', 'constexpr unsigned ReceiverUnlit'),
]), encoding='utf-8')
exe = out / ('world-composite' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_world_composite.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
