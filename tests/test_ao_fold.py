#!/usr/bin/env python3
# northlight-test:
"""0.3.174 G1: the contact AO and bloom composite folded into WorldComposite.

FOLD (world ready, no effect debug view): the AO pass runs AOContactBloom (bloom rgb, AO alpha),
the full-resolution legacy composite and the world's colour copy are skipped, and WorldComposite
forms original' = saturate(bloom*(1-saturate(o*ao)) + o*ao) before its own lines; the removal
smoothing multiplies its Scene reads by the AO. LEGACY (every other frame) keeps the old order
with a neutral (0,0,0,1) s10. A folded frame the world did not composite gets the legacy
composite afterwards. Float64 emulation plus a source/assembly audit; no game, Wine or GPU.
Writes ao-fold-validation.json.
"""

from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp; fp.use_source_modules()
from scripts.shaders.shader_sources import world_source_text
from shader_compiler import instructions
import json
import math
import random
import re

effects = fp.src('effects.hlsl').read_text()
world = world_source_text(fp.src('world_effects.hlsl'))
renderer = source_text(fp.src('renderer.cpp'))
wr = fp.src('world_renderer.h').read_text()
checks = {}
rng = random.Random(174)
LUM = (0.2126, 0.7152, 0.0722)


def clamp(v, lo=0., hi=1.):
    return min(max(v, lo), hi)


def bright(c):  # effects.hlsl Bright()
    return [x * clamp((sum(a * b for a, b in zip(c, LUM)) - 0.72) / 0.28) for x in c]


def bright_tap(c):  # AOContactBloom's single-mad weight
    return [x * clamp(sum(a * b for a, b in zip(c, LUM)) * (1 / 0.28) + (-0.72 / 0.28)) for x in c]


def legacy_bloom(taps):  # Composite tail: centre x4 plus four taps, *.125
    s = [4 * x for x in bright(taps[0])]
    for t in taps[1:]:
        s = [a + b for a, b in zip(s, bright(t))]
    return [x * .125 for x in s]


def fold_bloom(taps, options_x=.08):  # AOContactBloom rgb
    s = [4 * x for x in bright_tap(taps[0])]
    for t in taps[1:]:
        s = [a + b for a, b in zip(s, bright_tap(t))]
    return [x * (0.125 * options_x) for x in s]


def legacy_tail(o, ao, bloom, options_x=.08):  # Composite with Lighting.w = 0 (world ready)
    lit = [c * ao for c in o]
    lit = [l + b * options_x * (1 - clamp(l)) for l, b in zip(lit, bloom)]
    return [clamp(l) for l in lit]


def fold(o, ao, bloom_weighted):  # WorldComposite original'
    return [clamp(b * (1 - clamp(c * ao)) + c * ao) for c, b in zip(o, bloom_weighted)]


# 1. original' = the legacy composite tail (same ao, same bloom), sky/water included (ao 1)
worst = 0.
for _ in range(50000):
    o = [rng.random() * 1.1 for _ in range(3)]
    ao = 1. if rng.random() < .2 else rng.random()
    bloom = [rng.random() * 2 for _ in range(3)]
    a, b = legacy_tail(o, ao, bloom), fold(o, ao, [x * .08 for x in bloom])
    worst = max(worst, max(abs(x - y) for x, y in zip(a, b)))
checks[f"original' equals the legacy tail with Lighting.w=0 (max {worst:.1e} <= 1e-12)"] = worst <= 1e-12

# 2. AOContactBloom's bloom = the Composite bloom formula (the single-mad weight: <= 1e-6 relative)
rel = 0.
for _ in range(20000):
    taps = [[rng.random() * 1.05 for _ in range(3)] for _ in range(5)]
    a, b = [x * .08 for x in legacy_bloom(taps)], fold_bloom(taps)
    rel = max(rel, max(abs(x - y) / max(abs(x), 1e-6) for x, y in zip(a, b)))
checks[f'bloom equals the Composite formula incl. .125 and Options.x (max rel {rel:.1e} <= 1e-6)'] = rel <= 1e-6
entry = effects[effects.index('float3 ContactBloomRgb(float2 uv)'):effects.index('float3 NeighbourNormal(')]  # 0.3.201: the bloom is a helper shared with ContactBloom
checks['AOContactBloom: five Scene taps (centre x4, +-4 px per axis), .125*Options.x, AO alpha of AOImpl(uv,false)'] = (
    'float4 b = ImageAndClip.xyxy * float4(4, 0, 0, 4);' in entry
    and 'float3 bloom = BrightTap(tex2D(Scene, uv).rgb, 0) * 4.0;' in entry
    and all(f'bloom = BrightTap(tex2D(Scene, uv {s} b.{c}).rgb, bloom);' in entry for s in '+-' for c in ('xy', 'zw'))
    and 'return bloom * (0.125 * Options.x);' in entry
    and 'float4 AOContactBloom(float2 uv : TEXCOORD0) : COLOR0' in entry and 'return float4(ContactBloomRgb(uv), AOImpl(uv, false).a);' in entry
    and 'saturate(mad(dot(c, float3(0.2126, 0.7152, 0.0722)), 1.0 / 0.28, -0.72 / 0.28))' in effects
    and 'AOContact(' not in effects and 'float3 Bright(float3 c)' in effects)
asm = instructions(fp.src('AOContactBloom.bin.asm'))
texld = [i for i, l in enumerate(asm) if re.match(r'texld\s', l)]
flow = [i for i, l in enumerate(asm) if re.match(r'(if|rep|loop|break|ret|call)', l)]
checks[f'AOContactBloom: its {len(texld)} tex2D reads (texld, s0) precede all flow control (sky/water return included)'] = (
    len(texld) == 5 and all(asm[i].rstrip().endswith('s0') for i in texld) and flow and max(texld) < min(flow))
manifest = json.loads(fp.src('shader-build.json').read_text())['shaders']
checks[f"effects manifest: AOContactBloom {manifest['AOContactBloom']['static_instruction_slots']} <= 505, AOContact gone"] = (
    manifest['AOContactBloom']['static_instruction_slots'] <= 505 and 'AOContact' not in manifest)

# 3. the AO upsample: WorldComposite's depth-weighted tent on the half-res lighting grid
def upsample(ao_row, depth_row, x, z):
    """1D tent at full-res position x (half-res px units) with WorldComposite's depth weight."""
    base = math.floor(x - .5)
    f = x - .5 - base
    total = acc = 0.
    closest, fallback = 1e20, 1.
    for bit in (0, 1):
        k = min(max(base + bit, 0), len(ao_row) - 1)
        delta = abs(depth_row[k] - z)
        w = (f if bit else 1 - f) * math.exp(-delta / max(.15, z * .01))
        acc += ao_row[k] * w
        total += w
        if delta < closest:
            closest, fallback = delta, ao_row[k]
    return fallback if total < .02 else acc / total


leak = 0.
for z in (5., 20., 50.):
    step = 10 * max(.15, z * .01)
    depth = [z] * 8 + [z + step] * 8  # a silhouette: the far side is 10 tolerances deeper
    ao_row = [1.] * 8 + [0.] * 8  # dark behind, lit in front
    for i in range(80):
        x = 6 + i / 20
        if x < 8:
            leak = max(leak, 1 - upsample(ao_row, depth, x, z))
checks[f'silhouette (10 depth tolerances): AO transferred across <= 1e-3 (max {leak:.1e})'] = leak <= 1e-3
flat = [10.] * 16
ao_row = [1.] * 8 + [0.] * 8
bleed = min(x for x in (5 + i / 100 for i in range(301)) if upsample(ao_row, flat, x, 10.) < 1 - 1e-12)
checks[f'equal depth: the dark side reaches at most 1 half-res px across (from x={bleed:.2f}, edge at 8)'] = 8 - bleed <= 1.0 + 1e-9

# Extract the function itself: an unrelated helper removed after it must not
# invalidate the composition contract.
def function_text(text, signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]

# 4. wiring
effects_cpp = function_text(renderer, '    void renderEffects() {')
contact_cpp = fp.src('contact_ao_pass.h').read_text()
fold_line = 'const bool fold=world&&debugMode==0&&world->screenReady();'
legacy_before = 'if(!fold&&!legacyComposite())return;'
render_call = 'world->render(outputTarget,depthTex,width,height,sceneFormat,nearZ,farZ,worldMinDepth,worldMaxDepth,worldDebug,gpuProfile.get(),waterMask,fold?scene.get():nullptr,fold&&!neutralAOPending?ao:nullptr,frame,'
legacy_after = 'if(fold&&!world->composited){'
checks['proxy: FOLD condition, legacy composite before render only when not folding, after it only if not composited'] = (
    all(effects_cpp.count(s) == 1 for s in (fold_line, legacy_before, render_call, legacy_after))
    and 'if(neutralAOPending&&!clearNeutralAO())return;\n                bindEffects(ao);if(!legacyComposite())return;' in effects_cpp.split(legacy_after,1)[1]
    and effects_cpp.index(fold_line) < effects_cpp.index('NorthlightContactAO::render<CpuScope>') < effects_cpp.index(legacy_before)
    < effects_cpp.index(render_call) < effects_cpp.index(legacy_after) < effects_cpp.index('celestialDiscs->renderVeil(')
    and 'contactShader=aoActorUsed?actor.contact:(alphaOnly?aoOnlyPS:aoContactBloomPS);' in contact_cpp
    and 'ext->SetPixelShader(linearHdr||bounce==0.f?contactShader:aoPS);' in contact_cpp)
checks['menu: proven scene context uses the shared pipeline; screen-only fallback has no guessed colour bounce'] = (
    'if(world&&debugMode==0)' in effects_cpp and
    'const bool indirect=!(menuScene||(world&&world->screenReady())||ssaoView);' in effects_cpp and
    'indirect?NorthlightEffectRegisters::ContactBounce:0.f' in effects_cpp and
    'const bool celestial=celestialDiscs&&' in effects_cpp and
    '!menuScene' not in effects_cpp)
# SDR samples bloom from the completed water. HDR still draws depth-only AO
# early, before the deferred scene copy and decode.
deferred = effects_cpp.split('if(deferScene)prepareHdrWater=', 1)[1].split('hdrWaterReady=shadowState.restore();', 1)[0]
steps = ['if(finishSurface)finishSurface(shadows);', 'if(deferHdrWater)finishHdrWater(shadows);',
         '!copyScene()', 'if(deferSdrWater){', 'effectState();', 'if(!renderContact())return false;',
         'else if(!decodeHdr())return false;', 'supplyCoverage();']
checks['proxy: SDR bloom, scene copy and rain coverage follow the delayed surface exactly once'] = (
    'const bool deferSdrWater=finishSurface&&!hdr.active;' in effects_cpp
    and 'const bool deferScene=deferHdrWater||deferSdrWater;' in effects_cpp
    and 'if(!deferScene&&!copyScene())return;' in effects_cpp
    and 'if(!deferSdrWater&&!renderContact())return;' in effects_cpp
    and 'if(!deferScene)supplyCoverage();' in effects_cpp
    and all(effects_cpp.count(call) == 2 for call in ('copyScene()', 'renderContact()', 'supplyCoverage()'))
    and [deferred.index(s) for s in steps] == sorted(deferred.index(s) for s in steps)
    and 'else if(linearHdr&&fold)neutralAOPending=true;' in contact_cpp)
checks['proxy: shared effect state before early AO, delayed SDR AO and the late legacy composite'] = (
    renderer.count('    void effectState() {') == 1 and effects_cpp.split('world->gradeScene(', 1)[0].count('effectState();') == 3
    and effects_cpp.index('effectState();') < effects_cpp.index('bindEffects(nullptr);')
    and 'D3DRS_MULTISAMPLEANTIALIAS,TRUE' in function_text(renderer, '    void effectState() {')
    and 'kAoContactBloomShader' in renderer and 'kAoContactShader' not in renderer)
render_fn = wr[wr.index('    bool render(IDirect3DSurface9* targetSurface'):]
compositor = fp.src('world_composite.h').read_text()
screen_lighting = fp.src('world_screen_lighting.h').read_text()
temporal = function_text(fp.src('world_light_history.h').read_text(), 'bool resolveLighting(')
checks['world: copy skipped only with foldScene, Scene s0 = foldScene, s10 = AO or neutral LINEAR before the temporal quad'] = (
    'if(!foldedScene&&!check(d->StretchRect(target,nullptr,colorSurface_,nullptr,D3DTEXF_NONE),"world color copy"))return false;' in compositor
    and render_fn.index('prepareWorldShadowState();')<render_fn.index('renderDirectional(')<render_fn.index('composite.prepareScreenInput(d,targetSurface,foldScene!=nullptr,')<render_fn.index('publishFrameShaderBank(')
    and 'IDirect3DTexture9* textures[]={foldScene?foldScene:composite.scratchTexture(),' in render_fn
    and 'screenLighting.raw().texture,foldAO?foldAO:screenFallbacks.ao(),fogScreen.scratch().texture' in render_fn
    and temporal.count('d->SetTexture(10,in.ao);d->SetSamplerState(10,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(10,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);') == 1
    and temporal.index('SetTexture(10,') < temporal.index('NorthlightScreen::drawQuad(d,width,height),"temporal light pass"')
    and 'screenLighting.bindDistanceOnly(d,screenFallbacks.zero(),foldAO?foldAO:screenFallbacks.ao(),c[19][3]);' in render_fn[render_fn.index('history.resolveDistance('):render_fn.index('if(!renderLocalLighting(')]
    and 'd->SetTexture(10,ao);' in screen_lighting)
checks['world: composited cleared at entry, set right after the WorldComposite quad; neutral 1x1 (0,0,0,1) created and released'] = (
    'shadowsComposited=false;composited=false;lastRenderDebug=debug;' in render_fn
    and 'ok=check(quad(),"world composite");' in compositor
    and render_fn.index('composite.draw(')<render_fn.index('if(!composition.ok)return false;')<render_fn.index('composited=true;')
    and 'CreateTexture(1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr)' in fp.src('world_screen_fallbacks.h').read_text()
    and 'solid(d,ao_,0xff000000u,' in fp.src('world_screen_fallbacks.h').read_text()
    and 'releaseScreenFallbacks();' in wr and 'screenFallbacks.releaseScreen();' in fp.src('world_screen_resources.inl').read_text()
    and 'releaseScreen(){drop(ao_);' in fp.src('world_screen_fallbacks.h').read_text())
checks['diagnostic capture: the folded scene dump is labelled pre-AO'] = 'foldScene?"pre-AO (folded AO/bloom)":"post-AO composite"' in wr

# 5. shaders: WorldComposite folds, smoothRemoval reads the AO, removalScale has no floor
composite = function_text(world, 'float4 worldCompositeInputs(')
checks['ordinary WorldComposite delegates to the shared AO/fog implementation'] = 'return worldCompositeInputs(' in function_text(world, 'float4 worldComposite(')
checks['WorldComposite: AO in the tent, native fog preserved before surface AO, bloom bilinear'] = (
    'sampler2D AmbientOcclusion : register(s10);' in world
    and 'ao=mad(occlusion,weight,ao);' in composite and 'fallbackAO=tex2Dlod(AmbientOcclusion,float4(fallbackUV,0,0)).a;' in composite  # gh#80: the nearest tap's AO is read once after the tent
    and 'ao=relight&&!bottom?(total<.02?fallbackAO:ao/total):1;' in composite
    and 'float3 bloom=tex2D(AmbientOcclusion,uv).rgb;' in composite
    and composite.index('float3 fogPart=min((1-legacyT)*LegacyFogColor.rgb,original.rgb);')
    < composite.index('original.rgb=surfaceForLighting+fogPart;')
    < composite.index('float3 color=original.rgb;')
    < composite.index('if(relight){\n        // Thin receivers')
    < composite.index('color=worldHdrEncode(color);')
    < composite.index('color=mad(bloom,1-saturate(color),color);'))
checks['Water bottom uses bounce without applying dry contact AO to the transmitted light'] = (
    'float occlusion=1;' in composite
    and 'if(bottom)light=tex2Dlod(WaterBounce,float4(q,0,0));' in composite
    and 'if(bottom)fallbackLight=tex2Dlod(WaterBounce,float4(fallbackUV,0,0));' in composite
    and 'occlusion=tex2Dlod(AmbientOcclusion,float4(q,0,0)).a;' in composite
    and 'float4 body=tex2Dlod(WaterDiffuse,float4(uv,0,0));' in composite)
checks['smoothRemoval: centre and both compile-time tap variants multiply Scene by AO alpha; removalScale has no floor'] = (
    world.count('tex2Dlod(Scene,float4(q,0,0)).rgb*tex2Dlod(AmbientOcclusion,float4(q,0,0)).a') == 1
    and world.count('tex2Dlod(Scene,float4(tq,0,0)).rgb*tex2Dlod(AmbientOcclusion,float4(tq,0,0)).a') == 2
    and 'if(skipZeroTaps){' in world and '[branch]if(w>0)' in world and '[flatten]if(w>0)' in world
    and 'return max(legacyT*max(baseline,.15),scene-min(fog,scene));' in world and '.0001));' not in world[world.index('float3 removalScale('):world.index('float3 smoothRemoval(')])
wm = json.loads(fp.src('world-shader-build.json').read_text())['shaders']
# RemovalSmooth owns the scene and AO reads. TemporalLight also samples the
# receiver baseline and water mask for the local GI crease filter.
checks[f"WorldComposite and RemovalSmooth fit SM3 with AO, TemporalLight uses {wm['TemporalLight']['static_instruction_slots']} slots"] = (
    wm['WorldComposite']['static_instruction_slots'] <= 512 and wm['WorldComposite']['samplers'] == [0, 1, 2, 3, 7, 8, 9, 10, 11, 12]
    and wm['RemovalSmooth']['static_instruction_slots'] <= 512 and wm['RemovalSmooth']['samplers'] == [0, 1, 8, 10, 12, 14, 15]
    and wm['TemporalLight']['static_instruction_slots'] <= 400 and
    wm['TemporalLight']['samplers'] == [1, 8, 9, 11, 12, 14, 15])

# 6. no new key
config = [fp.src('quality_settings.h').read_text(), fp.src('windows-package/northlight-quality.ini').read_text(),
          fp.src('windows-package/README.txt').read_text(encoding='utf-8')]
checks['no new key in quality_settings.h, the ini or README'] = not any(
    k in text for k in ('AOFold', 'FoldAO', 'AmbientFold', 'BloomFold') for text in config)

vk = fp.REPO / 'scripts/integrations/wowdecomp'
receiver = fp.src('ao_actor_receiver.h').read_text()
shader_abi = (vk / 'shaders/ActorReceiver.glsl').read_text()
register = re.search(r"FirstRegister = (\d+)", receiver)[1]
assert f"regs.c[{register} + index / 4]" in shader_abi
for name in ('PointLighting', 'ProbeComposite', 'ProbeIrradiance', 'StaticSunComposite', 'WorldInspection'):
    assert 'uint receiver = originalReceiver(' in (vk / 'shaders' / (name + '.frag')).read_text(), name
translator = (vk / 'build_vulkan_effects.py').read_text()
assert 'ACTOR_AO = ("AOActorPrepare", "HBAOActorOnly", "GTAOActorOnly")' in translator
assert 'uniform usampler2D s4;' in translator and 'actorReceiverIndex(texelFetch(s4' in translator

for name, ok in checks.items():
    print(('PASS ' if ok else 'FAIL ') + name)
assert all(checks.values())
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
(out / 'ao-fold-validation.json').write_text(json.dumps({
    'scope': 'float64 emulation of the folded AO/bloom composite + source/assembly audit; no game, Wine or GPU.',
    'checks': checks, 'max_original_error': worst, 'max_bloom_relative': rel, 'silhouette_leak': leak}, indent=2) + '\n')
print('PASS AO fold: original\' equals the legacy tail, bloom formula, depth-aware AO, FOLD/LEGACY wiring')
