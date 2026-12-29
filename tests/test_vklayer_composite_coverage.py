#!/usr/bin/env python3
"""The Vulkan world composite protects alpha effects (cobwebs, smoke).

The layer's effect mask keeps alpha coverage in .a (rgb is additive light). The composite must be given that mask, switch on
its coverage input and read .a, or it relights a covered pixel as terrain, removes the fog the effect draw carries, and the fog
passes then skip the pixel because it is covered: the pixel comes out black (cobweb-unfogged-spell-fog-20261219)."""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REF = sys.argv[1] if len(sys.argv) > 1 else None   # a git revision to read the sources from (to prove the test fails before the fix)


def read(path):
    if REF:
        return subprocess.run(['git', 'cat-file', 'blob', f'{REF}:{path}'], cwd=ROOT, capture_output=True, text=True,
                              check=True).stdout.replace('\r\n', '\n')
    return (ROOT / path).read_text(encoding='utf-8').replace('\r\n', '\n')


composite = read('src/vklayer/world_composite.inl')
layer = read('src/vklayer/vk_layer_northlight.cpp')
build = read('scripts/build_vulkan_layer.py')

assert 'pass.textures[slot::EffectCoverage]={effect->view}' in composite, 'the composite is not given the effect mask'
assert 'rows[79][0]=1.f' in composite, 'EffectCoverageInfo.x is not switched on'
assert 'drawWorldComposite(dev,cb,*f,lighting,*preAo,receiverMarks,state.fog,effect)' in layer, 'the call site passes no effect mask'
variant = build.split("if table == 'Composite':", 1)[1].splitlines()[1]
assert '#define NORTHLIGHT_ADDITIVE_EFFECT_MASK 1' in variant
weight = read('shaders/world_effects_composite.hlsl').split('float3 effectWeight(', 1)[1]
mask = weight.split('#ifdef NORTHLIGHT_ADDITIVE_EFFECT_MASK', 1)[1].split('#else', 1)[0]
assert 'coverageTransmission=1-saturate(effect.a);' in mask and 'saturate(effect.r)' not in mask, \
    "the layer's composite shader must read coverage from alpha"
print('world composite coverage: ok')
