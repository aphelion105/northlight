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
    'haze and volumetric scattering use the background coverage': (
        re.search(r'float3hazed=ridgeAtmosphere\?color:horizonHaze\(color,.*?;color=mad\(hazed,fog\.a,fog\.rgb\*coverageTransmission\);', body)
        and 'lerp(' not in body
    ),
}

world_manifest = json.loads((fp.SHADERS / 'world-shader-build.json').read_text())['shaders']
for entry in ('WorldComposite', 'WorldCompositeHdr', 'WorldRidgeComposite', 'WorldRidgeCompositeHdr'):
    info = world_manifest[entry]
    checks[f'{entry} leaves s13 free within the SM3 budget'] = (
        13 not in info['samplers'] and info['static_instruction_slots'] <= 512
        and info['temporary_registers'] < 32
    )

rain_source = fp.SHADERS / 'rain_mask.hlsl'
rain_hash = hashlib.sha256(rain_source.read_bytes()).hexdigest()
effects = json.loads((fp.SHADERS / 'shader-build.json').read_text())
checks['the effects manifest tracks the dedicated rain source'] = (
    effects['rain_source_sha256'] == rain_hash
    and 'RainMaskMRT' not in (fp.SHADERS / 'effects.hlsl').read_text()
)
for entry, samplers, target, slots in (('RainMaskMRT', [0], 'ps_2_0', 32),
        ('RainColorMRT', [0], 'ps_2_0', 32), ('RainScrub', [0, 1], 'ps_2_0', 32),
        ('RainForeground', [0, 1, 2, 3], 'ps_3_0', 96), ('TideglassRetainRain', [0, 1, 4], 'ps_2_0', 32),
        ('TideglassForeground', [0, 1, 3, 4], 'ps_3_0', 48),
        ('TideglassLitForeground', [0, 1, 2, 3, 4], 'ps_3_0', 48)):
    info = effects['shaders'][entry]
    binary = fp.COMPILED / (entry + '.bin')
    checks[f'{entry} keeps its shader budget, sampler slots and current bytecode'] = (
        info['target'] == target and info['static_instruction_slots'] <= slots
        and info['samplers'] == samplers and info['source_sha256'] == rain_hash
        and binary.is_file() and hashlib.sha256(binary.read_bytes()).hexdigest() == info['sha256']
    )
rain = rain_source.read_text()
renderer = fp.src('renderer.cpp').read_text(encoding='utf-8')
generic_capture = renderer.partition('HRESULT effectCoverageDraw(')[2].partition('HRESULT projectedDraw(')[0]
checks['dedicated rain attachments leave the generic colour plane intact'] = (
    'if(!replay&&hdrRainDraw&&rainColorBound)return fallback();' in generic_capture
    and generic_capture.index('hdrRainDraw&&rainColorBound') < generic_capture.index('effectCoverage.draw(ext,write,native,replay')
)
checks['rain packing retains alpha-only foreground colour when separate RGB is unavailable'] = (
    'foreground.rgb * ForegroundInfo.y + background * (oldCoverage * ForegroundInfo.x)' in rain
    and '[branch] if (rain < .001)' in rain
    and 'tex2D(Scene, uv).rgb * oldCoverage' in rain
)
scrub = re.search(r'float4 RainScrub\([^{}]*\{([^{}]*)\}', rain)
checks['rain writes streak alpha to RT1 and the scrub clears changed depth'] = (
    'out float4 mask : COLOR1' in rain and 'mask = float4(1, 1, 1, c.a);' in rain
    and bool(scrub)
    and 'clip(abs(tex2D(Scene, uv).r - tex2D(Depth, uv).r) - 1e-6);' in scrub.group(1)
    and 'return 0;' in scrub.group(1)
)

checks['rain color and alpha feed the ordinary foreground composite'] = (
    'out float4 rain : COLOR2' in rain and 'rain = c;' in rain
    and '(scene - rainColor) / max(transmission,' in rain
    and 'float fogAlpha = rain;' in rain
    and 'if (ForegroundInfo.z > .5)' in rain
    and 'lerp(soft, storm, 2.0 / 3.0)' in rain
    and 'fogAlpha = lerp(rain, extinction, confidence)' in rain
    and '1 - (1 - fogAlpha) * (1 - oldCoverage)' in rain
    and 'nativeColor,effect,color' in comp
)
d3d11 = (fp.SRC / 'd3d11/d3d11_addon.cpp').read_text(encoding='utf-8')
checks['D3D11 finishes water before the first rain packet can return from the draw hook'] = (
    d3d11.index('frame.waterFinished=true;') < d3d11.index('s->weather->drawNativeRain(')
)
native = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
checks['source-linked Vulkan draws surface rain after late geometry and deferred liquid'] = (
    native.index('+        if (!lateRain) renderWeather();') < native.rindex('+        renderM2Translucency(M2PASS_1);')
    < native.index('+    if (api == GxApi_Vulkan) NorthlightVulkan::DrawDeferredSlime(liquidBank);')
    < native.index('+    if (lateRain) renderWeather();')
    and native.count('if (NorthlightVulkan::UseNorthlightRain()) blend = GxBlend_Alpha;') == 2
)
for name, ok in checks.items():
    print(('PASS ' if ok else 'FAIL ') + name)
sys.exit(0 if all(checks.values()) else 1)
