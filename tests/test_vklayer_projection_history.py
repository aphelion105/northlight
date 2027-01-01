#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan-headers
"""Vulkan projection history over synthetic indexed and opaque draws. No GPU or game."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
source = fp.src('vk_layer_northlight.cpp').read_text(encoding='utf-8')
state = fp.src('vklayer_device_state.inl').read_text(encoding='utf-8')


def section(text, start, end):
    offset = text.index(start)
    return text[offset:text.index(end, offset)]


(out / 'projection_device.inc').write_text(
    section(state, 'struct SetBinding {', 'struct ModuleClass {') +
    section(state, 'struct OpenPass {', '// A journaled command.'), encoding='utf-8')
(out / 'projection_frame.inc').write_text(
    section(source, 'constexpr uint32_t ProjectionRow=', '// Readable bytes of a mapping') +
    section(source, 'const unsigned char* actorBinding(Device* dev,', '// Count buffers') +
    section(source, 'bool readIndirectCount(', '// Runs use(bytes)') +
    '#include "culled_draws.inl"\n' +
    section(source, 'bool updateLiveProjection(', 'void noteFogDraw(') +
    section(source, 'struct OpaqueDrawCamera {', 'void requireDryFogCamera(') +
    section(source, 'nlvk::FrameState updateFrameState(', '// ---- draw classes') +
    section(source, 'bool readHazeCandidate(Device* dev,const OpenPass& pass,nlvk::HazeInputs& found,OpaqueDrawCamera* camera){',
            '// The world x view rows') +
    section(source, 'void useHazeInputs(nlvk::FrameState& state,const nlvk::HazeInputs& in){', '// This pass'),
    encoding='utf-8')
exe = out / 'projection-history.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', fp.SRC / 'core', '-I', layer.headers(None),
                  fp.TESTS / 'vklayer_projection_history.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
