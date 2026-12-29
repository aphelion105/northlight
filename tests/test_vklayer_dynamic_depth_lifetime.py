#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the fixed-depth copy registry with a failing CPU-only Vulkan dispatch."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
vk = fp.src('vk_layer_northlight.cpp').read_text(encoding='utf-8')
depth = fp.src('dynamic_depth.inl').read_text(encoding='utf-8')
registry = vk[vk.index('struct DynamicDepthRecord;'):vk.index('// Read once before the loader can create devices.')]
types = depth[:depth.index('template<class T>')]
factory = depth[depth.index('VkPipeline createDynamicDepthCopy('):depth.index('// All six fields belong')]
(out / 'depth_copy_registry.inc').write_text(registry + types, encoding='utf-8')
(out / 'depth_copy_factory.inc').write_text(factory, encoding='utf-8')
# Exercise the registration paths after classification with deterministic synthetic modules.
start = vk.index('void registerShaderModule(')
helpers = vk[vk.index(';', vk.index('void terrainShadowModule(')) + 1:start]
derivatives = vk[vk.index('if(cameraCandidate){', start):vk.index('VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(', start)]
(out / 'depth_copy_helpers.inc').write_text(helpers, encoding='utf-8')
(out / 'depth_copy_derivatives.inc').write_text(derivatives.rsplit('}', 1)[0], encoding='utf-8')
actor = fp.src('actor_shadow_device.inl').read_text(encoding='utf-8')
terrain = fp.src('terrain_shadow_device.inl').read_text(encoding='utf-8')
(out / 'depth_shadow_modules.inc').write_text(
    actor[actor.index('void actorShadowVertex('):actor.index('// The AO replay, fog receiver')] +
    terrain[terrain.index('void terrainShadowModule('):terrain.index('void terrainShadowPipeline(')],
    encoding='utf-8')
(out / 'depth_module_hooks.inc').write_text(
    vk[vk.index('VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule('):vk.index('#include "material_relief.inl"')],
    encoding='utf-8')
exe = out / ('depth-lifetime' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None),
                  *fp.test_include_flags(), fp.TESTS / 'vklayer_dynamic_depth_lifetime.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
