#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise production light and fog history recording with deterministic queues."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(name, start, end):
    source = fp.src(name).read_text(encoding='utf-8')
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


out = fp.output_dir()
subject = '\n'.join([
    section('vklayer_device_state.inl', 'struct HostTarget {', 'struct HostImmutableTexture {'),
    section('vklayer_device_state.inl', 'struct HostHistoryImages {', 'struct HdrWsiTimer;'),
    section('vklayer_device_state.inl', 'constexpr uint32_t HostTextures=', 'constexpr VkDeviceSize RegsBytes='),
    section('vklayer_device_state.inl', 'struct HostCompute {', '// blend: src.rgb'),
    'struct HostState : RecordingState {',
    section('vklayer_device_state.inl', '    std::unordered_map<const uint32_t*,VkShaderModule> modules;',
            '    std::unordered_map<HostKey,HostFrame,HostKeyHash> frames;'),
    section('vklayer_device_state.inl', '    std::unordered_map<uint64_t,HostHistoryImages>', '    // The far sun/moon maps'),
    '};',
    'namespace nlvk {',
    section('vklayer_logic.h', 'inline bool lightHistoryAccepts(', 'inline void legacyFogRows('),
    '}',
])
(out / 'temporal_state.inc').write_text(subject, encoding='utf-8')
(out / 'temporal_banks.inc').write_text(
    section('effect_host.inl', 'uint64_t historyExtent(', 'void hostFreeFrame('), encoding='utf-8')
(out / 'temporal_compute.inc').write_text('\n'.join([
    section('effect_host.inl', 'VkShaderModule hostShaderModule(', '// Under hostLock.'),
    section('effect_host.inl', 'bool hostComputeTransient(', '// A compute descriptor set of the frame'),
]), encoding='utf-8')
(out / 'temporal_lifecycle.inc').write_text('\n'.join([
    section('effect_host.inl', 'void hostDiscardRecordingsLocked(', 'void hostResetMagmaBake('),
    section('sky_flash.inl', 'void hostForgetRecordings(', '// Called once before any device teardown'),
    section('vk_layer_northlight.cpp', 'constexpr unsigned MaxInlineCopies=', 'bool claimWorld('),
    section('vk_layer_northlight.cpp', 'VkCommandBuffer copyInlineJournal(', 'std::atomic<unsigned long long> worldFlushesSkipped'),
    section('vk_layer_northlight.cpp', 'void forgetWorld(', 'bool collectWorld('),
    section('vk_layer_northlight.cpp', 'VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice device,',
            'VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer('),
    'VkResult reRecord(Device* dev,VkCommandBuffer cb,const VkCommandBufferBeginInfo* info){',
    section('vk_layer_northlight.cpp', '    const VkResult result=dev->BeginCommandBuffer(cb,info);', 'VKAPI_ATTR VkResult VKAPI_CALL EndCommandBuffer('),
    section('vk_layer_northlight.cpp', 'VKAPI_ATTR VkResult VKAPI_CALL EndCommandBuffer(VkCommandBuffer cb){',
            'std::string passBegin('),
]), encoding='utf-8')
(out / 'lighting_normals.inc').write_text(
    section('world_lighting.inl', 'const HostTarget* worldLightingNormals(', '// Draws raw, baseline and prelit.'), encoding='utf-8')
exe = out / ('temporal-publication' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_temporal_publication.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
