#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Vulkan sky submission and readback failure paths on a simulated queue."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
exe = out / ('sky-readbacks' + ('.exe' if sys.platform == 'win32' else ''))


def section(name, start, end):
    source = fp.src(name).read_text(encoding='utf-8')
    pos = source.index(start)
    return source[pos:source.index(end, pos)]


subject = '\n'.join([
    section('vklayer_device_state.inl', 'struct SkyReadback', 'struct LiquidImage'),
    'struct Device : FakeQueue { nlvk::aurora::State aurora; struct {',
    section('vklayer_device_state.inl', '    SkyVisReadback visReadback', '    nlvk::skytex::'),
    section('vklayer_device_state.inl', '    SkyFlashSlot flashSlots', '    std::atomic<bool> emissionMissingLogged'),
    '} skyTextures; };',
    section('sky_textures.inl', 'bool skyReadbackReady', 'bool skyCreateVisReadback'),
    section('sky_flash.inl', 'void drainSkyReadbacks', '// Replays recorded'),
    'void stamp(SkyFlashSlot* slot, uint64_t frameNow, const nlvk::FrameState& state) {',
    section('sky_flash.inl', '        slot->submittedFrame = frameNow;', '\n    }'),
    '}',
    section('aurora_radiance.inl', 'void auroraRadianceForgetCommands', 'bool auroraRadianceRecord'),
    'void capture(Device& dev, const nlvk::FrameState& state, VkCommandBuffer cb, VkCommandPool cbPool) {',
    '    auto& a=dev.aurora.angular; const uint64_t nowMs=GetTickCount64();',
    section('aurora_radiance.inl', '        a.capturedMap=state.map;', '\n    }'),
    '}',
])
(out / 'sky_readbacks_subject.inc').write_text(subject, encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_sky_readbacks.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
