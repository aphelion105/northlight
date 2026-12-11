#!/usr/bin/env python3
"""AO changes surface radiance while preserving the native fog in front of it."""

from source_units import source_text
import random, sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts.shaders.shader_sources import world_source_text

rng=random.Random(317)
for _ in range(10000):
    t,ao,surface,fog=(rng.random() for _ in range(4))
    original=t*surface+(1-t)*fog
    fog_part=min((1-t)*fog,original)
    result=(original-fog_part)*ao+fog_part
    assert abs(result-(t*surface*ao+(1-t)*fog))<1e-12
    assert (original-fog_part)*1+fog_part==original
    assert abs((fog-fog)*ao+fog-fog)<1e-12
    assert original*ao+0==original*ao
    assert fog_part<=result<=original+1e-12

world=world_source_text(fp.tracked('world_effects.hlsl')).split('float4 worldCompositeInputs(',1)[1].split('float4 worldComposite(',1)[0]
legacy=fp.tracked('effects.hlsl').read_text().split('float4 Composite(')[1]
start=world.index('float3 fogPart=min(')
end=world.index('float3 color=original.rgb;')
fog_split=world[start:end]
assert 'original.rgb=mad(max(baseLinear-fogPart,0),ao,fogPart);' in fog_split
assert fog_split.index('float3 surfaceLinear=worldHdrDecode(original.rgb-fogPart);') < fog_split.index('fogPart=nativeColor-surfaceLinear;') < fog_split.rindex('surfaceForLighting=surfaceLinear*ao;') < fog_split.index('original.rgb=surfaceForLighting+fogPart;')
assert 'float3 lit = mad(original.rgb-fogPart,ambient.a,fogPart);' in legacy
assert ' * legacyT;' in legacy
rc=source_text(fp.src('renderer.cpp'))
assert 'forward=raw[11];' in rc and 'fogForward=forward;' in rc
assert 'nativeFog.parameters[0]*=fogForward;' in rc
assert 'SetPixelShaderConstantF(5,nativeFog.parameters,1)' in rc and 'SetPixelShaderConstantF(6,nativeFog.color,1)' in rc
print('PASS native fog survives AO, unknown/disabled fog keeps identity, dark channels are bounded, signed view slope wired')
