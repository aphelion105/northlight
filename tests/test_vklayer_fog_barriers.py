#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Record the layer's fog upload barriers with a fake device, without a GPU."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


host = fp.src('effect_host.inl').read_text(encoding='utf-8')
state = fp.src('vklayer_device_state.inl').read_text(encoding='utf-8')
vk = fp.src('vk_layer_northlight.cpp').read_text(encoding='utf-8')
out = fp.output_dir()
(out / 'fog_texture_state.inc').write_text(section(state, 'struct HostImmutableTexture {', 'struct HostKey {'), encoding='utf-8')
(out / 'fog_terrain_state.inc').write_text(section(state, '    struct UploadCompletion {', '    struct AppearanceUpload {'), encoding='utf-8')
(out / 'fog_noise_state.inc').write_text(section(state, '    struct NoiseVolume {', '    HostImmutableTexture menuSnowArt'), encoding='utf-8')
# Stub Vulkan allocations and worker scheduling, but keep the production lifecycle and barriers.
paths = [
    section(host, 'void hostFreeImmutable(', 'bool hostAllocateImmutable('),
    section(host, 'bool hostCreateImmutable(', '// New contents for a texture'),
    section(host, 'VkPipelineStageFlags hostFogReaders(', '// ---- recording ----').replace('std::async(', 'launch('),
    section(host, 'struct HostRowScope {', '// Records a prepared pass'),
    section(host, 'void HostFrame::UploadCompletion::restart(', 'void freeStockAppearanceUpload('),
    section(vk, 'VkImageView uploadFogTerrain(', 'std::shared_ptr<const NorthlightRegionalFog::Field> fogTerrain('),
    '''void configure(Device* dev,const VkDeviceCreateInfo* info,const VkQueueFamilyProperties* family,
                      uint32_t families,VkFormatProperties format){''',
    section(vk, 'uint32_t timestampBits=64,', 'dev->host.temporal.configure('),
    section(vk, 'constexpr VkFormatFeatureFlags froxelFlags=', 'dev->hdrBlendSupported='),
    section(vk, 'dev->host.compute.storageImages=', 'dev->host.magmaGlowSupported='),
    '}',
]
(out / 'vklayer_fog_paths.inl').write_text('\n'.join(paths), encoding='utf-8')
exe = out / ('fog-barriers' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_fog_barriers.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=20)
