#!/usr/bin/env python3
# northlight-test:
"""Check rain coverage in the world composite and the dedicated MRT shaders."""
import hashlib
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts.shaders.shader_sources import world_source_text

world = world_source_text(fp.SHADERS / 'world_effects.hlsl')
comp = world.partition('float4 worldCompositeInputs(')[2].partition('\nfloat4 worldComposite(')[0]
comp = ''.join(comp.split())
blend = re.search(r'if\(PassInfo\.z<\.5\)\{([^{}]*)\}', comp)
body = blend.group(1) if blend else ''
checks = {
    'rain aliases RegionalFog on sampler s13': all(
        f'sampler2D {sampler} : register(s13);' in world for sampler in ('RainMask', 'RegionalFog')
    ),
    'only normal composition samples rain coverage, with the base-lighting skip guard': (
        len(re.findall(r'\btex\w*\s*\(\s*RainMask\b', world)) == 1
        and 'floatrain=0;' in body
        and 'if(!baseLighting||CompositeWork.z<.5)rain=tex2Dlod(RainMask,float4(uv,0,0)).r;' in body
    ),
    'rain blends the hazed and fogged scene back toward its unfogged color': bool(re.search(
        r'float3unfogged=color;.*float3hazed=horizonHaze\(color,.*?;'
        r'float3fogged=mad\(hazed,fog\.a,fog\.rgb\*coverageTransmission\);'
        r'color=lerp\(fogged,unfogged,rain\);', body
    )),
}

world_manifest = json.loads((fp.SHADERS / 'world-shader-build.json').read_text())['shaders']
for entry in ('WorldComposite', 'WorldCompositeHdr'):
    info = world_manifest[entry]
    checks[f'{entry} samples s13 within the SM3 budget'] = (
        13 in info['samplers'] and info['static_instruction_slots'] <= 512
        and info['temporary_registers'] < 32
    )

rain_source = fp.SHADERS / 'rain_mask.hlsl'
rain_hash = hashlib.sha256(rain_source.read_bytes()).hexdigest()
effects = json.loads((fp.SHADERS / 'shader-build.json').read_text())
checks['the effects manifest tracks the dedicated rain source'] = (
    effects['rain_source_sha256'] == rain_hash
    and 'RainMaskMRT' not in (fp.SHADERS / 'effects.hlsl').read_text()
)
for entry, samplers in (('RainMaskMRT', [0]), ('RainScrub', [0, 1])):
    info = effects['shaders'][entry]
    binary = fp.COMPILED / (entry + '.bin')
    checks[f'{entry} keeps its ps_2_0 budget, sampler slots and current bytecode'] = (
        info['target'] == 'ps_2_0' and info['static_instruction_slots'] <= 32
        and info['samplers'] == samplers and info['source_sha256'] == rain_hash
        and binary.is_file() and hashlib.sha256(binary.read_bytes()).hexdigest() == info['sha256']
    )
rain = rain_source.read_text()
scrub = re.search(r'float4 RainScrub\([^{}]*\{([^{}]*)\}', rain)
checks['rain writes streak alpha to RT1 and the scrub clears changed depth'] = (
    'out float4 mask : COLOR1' in rain and 'mask = float4(1, 1, 1, c.a);' in rain
    and bool(scrub)
    and 'clip(abs(tex2D(Scene, uv).r - tex2D(Depth, uv).r) - 1e-6);' in scrub.group(1)
    and 'return 0;' in scrub.group(1)
)


def lerp(a, b, weight):
    return tuple(x + (y - x) * weight for x, y in zip(a, b))


unfogged = (.2, .5, .9)
hazed = lerp(unfogged, (.6, .7, .8), .35)
fogged = tuple(color * .7 + fog for color, fog in zip(hazed, (.05, .04, .03)))
checks['zero rain coverage leaves the fogged color'] = lerp(fogged, unfogged, 0) == fogged
checks['full rain coverage restores the unfogged color'] = lerp(fogged, unfogged, 1) == unfogged
checks['half rain coverage gives the midpoint'] = all(
    abs(mixed - (a + b) / 2) < 1e-12
    for mixed, a, b in zip(lerp(fogged, unfogged, .5), fogged, unfogged)
)

for name, ok in checks.items():
    print(('PASS ' if ok else 'FAIL ') + name)
sys.exit(0 if all(checks.values()) else 1)
