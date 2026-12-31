#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise effect host and lamp cube allocation and retry with a failing Vulkan dispatch."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
vk = fp.SRC / 'vklayer'
cubes = (vk / 'point_shadow_cubes.inl').read_text(encoding='utf-8')
actors = (vk / 'lamp_actor_shadow.inl').read_text(encoding='utf-8')
mirror = (vk / 'tideglass_static_mirror.inl').read_text(encoding='utf-8')
host = (vk / 'effect_host.inl').read_text(encoding='utf-8')
state = (vk / 'vklayer_device_state.inl').read_text(encoding='utf-8')
menu = (vk / 'menu_weather.inl').read_text(encoding='utf-8')
(out / 'immutable_upload_types.inc').write_text(
    state[state.index('struct HostTarget {'):state.index('struct HostKey {')], encoding='utf-8')
start = cubes.index('\n', cubes.index('history.submitting.load()', cubes.index('unsigned drawPointShadows(')))
(out / 'point_cube_demand.inc').write_text(cubes[start:cubes.index('if(c.replayable)', start)], encoding='utf-8')
(out / 'point_cube_alloc.inc').write_text(
    host[host.index('bool hostCreateRegs('):host.index('// A single-attachment colour pass.')] +
    host[host.index('VkShaderModule hostShaderModule('):host.index('VkPipeline hostPipeline(')] +
    host[host.index('bool hostImage('):host.index('// The world pass')] +
    host[host.index('const HostTarget* hostTarget('):host.index('// A target of the device')] +
    host[host.index('void hostFreeImmutable('):host.index('// The fog field and noise')] +
    menu[menu.index('HostTexture hostMenuSnowArt('):menu.index('bool drawMenuWeatherFrame(')] +
    mirror[mirror.index('bool staticMirrorLayout('):mirror.index('std::shared_ptr<const DeviceArena> uploadStaticMirror(')] +
    cubes[:cubes.index('struct PointCubeWork {')] +
    actors[actors.index('void lampMergeFree('):actors.index('VkDescriptorSet lampMergeSet(')] +
    'const HostTarget* lampDepth(Device* dev,HostFrame& frame){ using nlvk::PointShadowCubes;const HostTarget* depth=nullptr;\n' +
    actors[actors.index('depth=hostTarget('):actors.index('framebuffer=hostFramebuffer(')] +
    'return depth;\n}\n', encoding='utf-8')
exe = out / ('point-resources' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++23', '-O0', '-UNDEBUG',
                  '-I', out, '-I', vk, '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_point_resources.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
