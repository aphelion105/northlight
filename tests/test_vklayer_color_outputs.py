#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise Vulkan colour outputs and resource retries with the production host and a recording device."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def fallible(source):
    # Fail the host's cache allocation independently of the recording device.
    return source.replace('std::vector<', 'CacheVector<').replace('std::unordered_map<', 'CacheMap<')


out = fp.output_dir()
vk = root / 'src' / 'vklayer'
state = (vk / 'vklayer_device_state.inl').read_text(encoding='utf-8')
host = (vk / 'effect_host.inl').read_text(encoding='utf-8')
(out / 'color_outputs_state.inc').write_text('\n'.join([
    section(state, 'constexpr uint32_t HostTextures=', 'constexpr VkDeviceSize RegsBytes='),
    section(state, 'struct HostTarget {', 'struct HostImmutableTexture {'),
    section(state, 'struct HostKey {', 'struct MagmaPatterns;'),
    section(state, 'struct HostPass {', 'struct HostCompute {'),
    section(state, 'struct HostFrame {', '    HostHistoryImages* history='),
    section(state, '    VkImageView depth=VK_NULL_HANDLE;', '    struct TerrainUpload {'),
    section(state, '    struct Fb {', '    struct Set {HostTexture'),
    fallible(section(state, '    struct Set {HostTexture', '    std::vector<std::shared_ptr<const nlvk::static_mirror::DeviceArena>>')),
    '};',
    'struct HostState { VkPipelineLayout layout=1; VkShaderModule vertex=1;',
    section(state, '    VkSampler nearest=', '    VkPipelineLayout layout=VK_NULL_HANDLE;'),
    section(state, '    VkBuffer weatherArt=', '    struct NoiseVolume {'),
    '    struct { VkDescriptorSetLayout setLayout=2; } compute;',
    '    std::unordered_map<HostKey,HostFrame,HostKeyHash> frames;',
    fallible(section(state, '    struct PassKey {', '    // Keep allocation retries')),
    '};',
]), encoding='utf-8')
(out / 'color_outputs_host.inc').write_text('\n'.join([
    section(host, 'uint32_t deviceMemoryType(', '// Under hostLock.'),
    section(host, 'bool hostImage(', '// The world pass'),
    section(host, 'HostFrame* hostFrame(', '// A target of the device'),
    section(host, 'bool hostAllocationFailed(', '// A failed driver call'),
    section(host, 'VkRenderPass hostRenderPass(', 'bool hostImage('),
    section((vk / 'vk_layer_northlight.cpp').read_text(encoding='utf-8'),
            'VkRenderPass opaqueDepthRestorePass(', 'const HostTarget* restoreOpaqueDepth('),
    section(host, 'VkFramebuffer hostFramebuffer(', '// ---- timing ----'),
    section(host, 'VkDescriptorSet hostComputeSet(', '// Records one dispatch.'),
    section(host, 'struct HostDrawState {', '// A command buffer may be reset'),
]), encoding='utf-8')
exe = out / ('color-outputs' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), *fp.test_include_flags(),
                  root / 'tests' / 'vklayer_color_outputs.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
