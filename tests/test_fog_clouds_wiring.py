#!/usr/bin/env python3
# northlight-test:
"""0.3.199 (fog clouds): wiring of the moving fog banks - source checks, no compiler.
The FogClouds shader (own entry after FogBlur), the c60..c63 CloudInfo block (.yzw only),
the pass guarded by the derived frame with every state the later passes read put back, the CPU sigmaAt mirror under the same guard,
and nothing new on the game thread (stream hooks, proxies, snapshots)."""
from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from scripts.shaders.shader_sources import world_source_text
import json
import hashlib
import re

w=source_text(fp.src('world_renderer.h'))
noise_worker=fp.src('fog_cloud_noise.h').read_text()
bank=fp.src('world_frame_constants.inl').read_text()
resources=fp.src('world_screen_resources.inl').read_text()
regional=fp.src('world_regional_fog_gpu.h').read_text()
h=world_source_text(fp.SHADERS/'world_effects.hlsl')
py=(fp.REPO/'scripts'/'shaders'/'compile_world_shaders.py').read_text()
manifest=json.loads((fp.SHADERS/'world-shader-build.json').read_text())['shaders']
checks={}
for entry in ('WorldFogActor','FogCloudsActor'):
 item=manifest[entry]
 checks[entry+': bounded extended variant and generated runtime slot requirement']=(512<item['static_instruction_slots']<=768 and item['temporary_registers']<=32 and item['sha256']==hashlib.sha256((fp.COMPILED/(entry+'.bin')).read_bytes()).hexdigest() and f"k{entry}ShaderSlots = {item['static_instruction_slots']}" in fp.src('world_compiled_shaders.h').read_text())
checks['cpp: exact actor variants require device slots and release with baseline']=('caps.MaxPixelShader30InstructionSlots>=std::max(kWorldFogActorShaderSlots,kFogCloudsActorShaderSlots)' in regional and 'drop(actor_);\n        drop(actorClouds_);' in regional and 'regionalFogGpu.createOptional(d);' in resources)
checks['hlsl: baseline and integrated entries are explicit']=all(t in h for t in ('return worldFog(uv,false);','return worldFog(uv,true);','return fogClouds(uv,false);','return fogClouds(uv,true);'))
fc=manifest.get('FogClouds',{})
names=re.findall(r'\("(\w+)", "[vp]s_3_0"\)',py)

# shader entry and build
checks['build: FogClouds is an ENTRIES member placed right after FogBlur']=('FogBlur' in names and 'FogClouds' in names and names.index('FogClouds')==names.index('FogBlur')+1)
checks['manifest: FogClouds ps_3_0, <= 512 slots, < 32 temporaries, samples s14 (the volume)']=(fc.get('target')=='ps_3_0' and fc.get('static_instruction_slots',999)<=512 and fc.get('temporary_registers',99)<32 and 14 in fc.get('samplers',[]))
checks['manifest: WorldFog matches its bytecode and fits SM3']=(
    manifest['WorldFog']['sha256']==hashlib.sha256((fp.COMPILED/'WorldFog.bin').read_bytes()).hexdigest()
    and manifest['WorldFog']['static_instruction_slots']<=512)
checks['manifest: s14 is read by no fog-stage entry other than FogClouds (FogBlur, WorldComposite, LocalFog, WorldFog)']=all(14 not in manifest[n]['samplers'] for n in ('FogBlur','WorldComposite','LocalFog','WorldFog'))
checks['compiled: FogClouds.bin exists']=(fp.COMPILED/'FogClouds.bin').exists()
gen=fp.src('world_compiled_shaders.h').read_text()
checks['generated header: kFogCloudsShader']='static const DWORD kFogCloudsShader[]' in gen

# HLSL
code=re.sub(r'//[^\n]*','',h)
checks['hlsl: CloudInfo[4] at c60 and sampler3D CloudNoise at s14']=('float4 CloudInfo[4] : register(c60);' in h and 'sampler3D CloudNoise : register(s14);' in h)
checks['hlsl: CloudInfo read by component only; .x only c61.x / c62.x / c63.x (the bank values until the lamp fog batches overwrite them) and 0.3.200 c60.x (the interval)']=(
    set(re.findall(r'CloudInfo\[(\d)\]\.x',code))<={'0','1','2','3'} and code.count('CloudInfo[0].x')==1 and 'CloudInfo[0].yzw' in code and 'CloudInfo[1].yzw' in code and not re.search(r'CloudInfo(\[\d\])?[^.\w\[]',code.replace('float4 CloudInfo[4]','')))
checks['hlsl: the .x ownership is documented at the declaration']='overwrite c59..c66 .x with LocalLightFog' in h
i=h.index('float4 FogBlur(');j=h.index('float4 fogClouds(');k=h.index('// Distant haze toward the WORLD horizon')
checks['hlsl: FogClouds sits after FogBlur and before the horizon haze section (WorldFog slice for test_fog_motion unchanged)']=i<j<k and h.index('float4 worldFog(')<h.index('// Glow of')<i
body=h[j:h.index('// 0.3.199 (fog temporal): temporal accumulation')] # 0.3.199 (fog temporal): FogTemporal follows FogClouds
checks['hlsl: no jitter or history, 40 world-fixed intervals (0.3.200: fewer at reduced GpuBudgetMs levels via c60.x), returns (0,0,0,1) with no cloud']=('mad(FogInfo.w,1.0/40,CloudInfo[0].x)' in body and 'i<41' in body and 'the host draws this pass only when c21.x >= .5' in body and 'jitter' not in body and 'frac(major.y*(major.x<0?-1:1)/spacing)' in body)
checks['hlsl: the cloud sigma matches the CPU sigma (.65/.35 mix, quantile threshold x sharpness ramp, squared height falloff, zone .7, sigmaMax, field coverage x near fade)']=all(s in body for s in (
    'saturate(mad(nL,CloudInfo[3].w,mad(nS,CloudInfo[3].x,CloudInfo[2].y)))','saturate(1-altitude/max(mad(nL,CloudInfo[2].z,WeatherInfo.y),.001))','mad(saturate(mad(field.w,1/3.75,-1.25/3.75)),-.3,1)',
    '[branch]if(min(valid,CloudInfo[2].x-altitude)>0){','[branch]if(nL>CloudInfo[1].x){','CloudInfo[2].w*valid*nearFade','tex3Dlod(CloudNoise,float4(rel*CloudInfo[3].y+CloudInfo[0].yzw,0))','tex3Dlod(CloudNoise,float4(rel*CloudInfo[3].z+CloudInfo[1].yzw,0))'))
checks['hlsl: direct part soft-capped by FogInfo.z, shadowed by fogShadow, branch only inside a cloud']=('cap=max(FogInfo.z,.0001)' in body and 'fogShadowProjected(shadowOrigin+shadowRay*((start+end)*.5))' in body and '[branch]if(sigma>0)' in body)

wf=h[h.index('float4 worldFog('):h.index('// Glow of')]
exact=['float profile=saturate((field.w-2.5)/2.5);','float groundHeight=lerp(field.w,6,RegionalFogInfo.w*(1-profile));','float vertical=saturate(1-altitude/max(groundHeight,.001));',
    'float groundSigma=max(field.y+field.z*RegionalFogInfo.w,0)*FogStrength*vertical*vertical;','float altitude=p.z-field.x;','float valid=altitude>=0?coverage:0;',
    'float nearFade=saturate(((start+end)*.5-FogRange.x)*FogRange.y);nearFade*=nearFade*(3-2*nearFade);'.replace('((start+end)*.5-FogRange.x)','(mid-FogRange.x)')]
checks['hlsl: FogClouds copies WorldFog\'s groundSigma lines (profile, groundHeight, vertical, groundSigma), altitude and valid exactly; nearFade with mid for (start+end)*.5']=all(l in body and l.replace('(mid-FogRange.x)','((start+end)*.5-FogRange.x)') in wf for l in exact)
checks['hlsl: base fog only attenuates the cloud light (tBase; the ambient does not carry it: the blend already multiplies the fog by tCloud), alpha out stays tCloud; air term is the documented constant floor WeatherInfo.w (slot budget)']=(
    'tauBase+=baseSigma*stepSize;' in body and 'float weight=tCloud*absorb;' in body and 'directWeight+=exp(-tauBase)*weight*visibility*lerp(1,heightFade,SunDirection.w)*moonCloudVisibility(p,FogMoonCloudAtlas);' in body and '[branch]if(actorIntegration&&FogActorInfo.x>0&&visibility>0)visibility=fogCombineActor(visibility,tiledActor?fogActorShadowTiled(actorOrigin+actorRay*start,actorRay*stepSize):fogActorShadow(actorOrigin+actorRay*start,actorRay*stepSize));' in body and 'ambientWeight+=weight;' in body and 'float airSigma=WeatherInfo.w;' in body and 'for the slot budget' in body and body.rstrip().endswith('directScatter,tCloud);\n}'.rstrip()))
# renderer wiring
checks['cpp: noise generated off the game and render threads on first need (std::thread, detached, leaked holder), logged once']=(
    'std::thread([this]' in noise_worker and '.detach()' in noise_worker and 'static auto* noise=new NorthlightFogClouds::NoiseWorker' in w
    and 'WORLD fog clouds noise ms=%.1f' in w and 'fogCloudNoise().request()' in w)
checks['cpp: volume created lazily, L8 with an A8R8G8B8 fallback, honours the pitches and the memory guard, one failure disables the clouds only']=(
    'D3DFMT_L8' in regional and 'D3DFMT_A8R8G8B8,D3DPOOL_MANAGED' in regional and 'box.SlicePitch' in regional and 'box.RowPitch' in regional and 'memoryPressure' in w[w.index('bool ensureCloudNoise()'):w.index('bool ensureCloudNoise()')+600] and 'noiseFailed_=true' in regional)
checks['cpp: shader created non-fatally, shader and volume released with the others']=(
    'create(d,kFogCloudsShader,clouds_);' in regional and 'regionalFogGpu.reset();' in w
    and 'drop(clouds_);' in regional and 'drop(noise_);' in regional)
checks['cpp: frame derived from the settings; active only with the fog effect, no debug view, noise and shader ready']=(
    'NorthlightFogClouds::derive(a.imported.valid?0:quality.fogClouds,unsigned(std::lround(float(quality.fogCloudDensity)*denseDamp)),wx.fog,c[31][3],cloudWind,context.camera,fogCloudNoise().ready.load(std::memory_order_acquire)?&fogCloudNoise().quantiles:nullptr,cloudLush)' in w and
    'cf.active=cf.active&&effects.fog&&debug==0&&regionalFogGpu.clouds()&&ensureCloudNoise();' in bank and w.index('c[31][3]=NorthlightRegionalFog::nightFactor')<w.index('NorthlightFogClouds::derive('))
checks['cpp: c59.y and c60..c63 written only while active, by shaderConstants (0.3.200: c60.x, the interval, only at a reduced level and while active)']=(
    bank.count('if(cf.active){\n            NorthlightFogClouds::shaderConstants(cf,&c[59]);')==1 and re.findall(r'c\[(6[0-3])\]\[(\d)\]=',w+bank)==[('60','0')] and 'if(gpuBudgetLevel){if(cf.active)c[60][0]=NorthlightGpuBudget::spacingDelta(' in bank and 'c[59][1]' not in w+bank)
# the pass
fog=fp.src('world_atmospheric_fog.inl').read_text()
gpu=fp.src('world_atmosphere_commands.h').read_text()
a=fog.index('if(in.clouds&&c[21][0]>=.5f){');b=fog.index('commands.restoreLighting(',a)
pas=fog[a:b]
cloud_setup=gpu[gpu.index('void beginClouds('):gpu.index('HRESULT drawClouds(')]
cloud_restore=gpu[gpu.index('void endClouds('):gpu.index('void restoreLighting(')]
checks['cpp: the pass is guarded by cf.active and the field-ready flag, between the source loop and the c17/c18 restore (before lamp fog)']=(
    fog.index('"celestial volumetric raymarch"')<a<b<fog.index('if(!drawAtmosphericFog(')<fog.index('if(effects.fog&&localFogActive&&')
    and fog.count('commands.drawClouds(cloudShader,w/2,h/2)')==1 and fog.count('"fog clouds raymarch"')==1)
checks['cpp: fade preserves actor/tiled and baseline selection, rebinding in the same guarded phase']=(
    'cloudFade=quality.godrays&&geometryReady&&shadowVolumeTransitionActive(firstSource);if(cloudFade)bindShadowTransition(firstSource);' in pas
    and pas.index('if(cloudFade)bindShadowTransition(firstSource);')<pas.index('cloudShader=!quality.godrays?regionalFogGpu.ambientClouds():cloudFade?')<pas.index('"fog clouds raymarch"')
    and 'shadowTransition.cloudsShader(fogActorCurrent,fogActorTiledCurrent)' in pas
    and 'fogActorTiledCurrent?actorMaps.cloudsTiled():regionalFogGpu.actorClouds()' in pas)
checks['cpp: the pass draws with ONE / SRCALPHA colour and ZERO / SRCALPHA alpha, volume on s14 WRAP + LINEAR, first source']=(
    'bindSource(firstSource,true);' in pas and 'commands.beginClouds(regionalFogGpu.noise(),cloudFog,cloudColour)' in pas
    and all(s in cloud_setup for s in ('bindNoise(noise)','D3DRS_DESTBLEND,D3DBLEND_SRCALPHA',
        'D3DRS_SEPARATEALPHABLENDENABLE,TRUE','D3DRS_SRCBLENDALPHA,D3DBLEND_ZERO','D3DRS_DESTBLENDALPHA,D3DBLEND_SRCALPHA'))
    and 'SetTexture(14,noise)' in gpu and 'SetSamplerState(14,D3DSAMP_ADDRESSW,D3DTADDRESS_WRAP)' in gpu
    and 'SetSamplerState(14,D3DSAMP_MINFILTER,D3DTEXF_LINEAR)' in gpu)
checks['cpp: source, blend, write mask, fog shader and noise sampler restored after the cloud draw']=(
    all(s in pas for s in ('const bool sameSource=lastFogSource==firstSource&&lastFogFirst;',
        'if(!sameSource)bindSource(firstSource,true);','if(!sameSource)bindSource(lastFogSource,lastFogFirst);',
        'commands.endClouds(c[25],lastFogFirst,fogVolumeShader(fogAmbientOnlyCurrent,fogActorCurrent,fogActorTiledCurrent))'))
    and all(s in cloud_restore for s in ('D3DRS_SRCBLEND,D3DBLEND_ONE','D3DRS_DESTBLEND,D3DBLEND_ONE','D3DRS_BLENDOP,D3DBLENDOP_ADD',
        'D3DRS_SEPARATEALPHABLENDENABLE,FALSE','sourceMode(first)','SetPixelShader(shader)','restoreNoiseSlot()'))
    and 'D3DRS_ALPHABLENDENABLE,!first' in gpu and 'D3DRS_COLORWRITEENABLE,first?15:7' in gpu
    and all(s in gpu[:gpu.index('public:')] for s in ('SetTexture(14,nullptr)','D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP','D3DSAMP_MINFILTER,D3DTEXF_POINT'))
    and pas.index('bindSource(lastFogSource')<pas.index('commands.endClouds(') and 'GetRenderState' not in pas+gpu)
checks['cpp: the source loop records the state its last iteration left']='lastFogSource=source;lastFogFirst=first;first=false;' in fog
checks['cpp: FogMarch closes the base source loop even without clouds; FogClouds stays inside the cloud guard']=(
    fog.count('profile->mark("FogMarch")')==1 and fog.index('lastFogSource=source;lastFogFirst=first;first=false;')<fog.index('profile->mark("FogMarch")')<a
    and 'profile->mark("FogMarch")' not in pas and pas.count('profile->mark("FogClouds")')==1)
# sigmaAt mirror
mirror=[l for l in w.splitlines() if 'cloudy+=NorthlightFogClouds::sigmaAt(' in l] # the WorldFog sum; SpellFog's own lambda (below) is a second caller
# 0.3.200 (jobs): the mirror runs in atmosphereWork (a job with ReplayJobs=1) before ensureCloudNoise (the device) is decided: the cloud term is
# added to a second sum (cloudy) for a candidate pass, and the bank takes that sum only when cf.active is final (same value as the old sigma+=).
checks['cpp: lamp/veil density shares the bilinear medium; clouds require valid above-ground coverage and a candidate pass']=(
    len(mirror)==1 and 'if(!cloudCandidate)return 0.f;' in w[w.index('const auto clouds=[&]'):] # SpellFog's march adds clouds only for a candidate pass too
    and mirror[0].strip().startswith('if(clouds&&cloudCandidate&&sample.coverage>0&&lz>=sample.ground){') and 'cloudy+=NorthlightFogClouds::sigmaAt(cloudData,cf,context.camera,point,sample.ground,sample.height,sample.coverage)' in mirror[0] and
    w.index('sigma=NorthlightSpellFog::sigma(field,medium,lx,ly,lz,sample);cloudy=sigma;')<w.index(mirror[0])<w.index('return sigma;')
    and 'const bool cloudCandidate=cf.active&&effects.fog&&debug==0&&regionalFogGpu.clouds();' in w and 'skyTransmittanceFrame=cf.active?atmosphere.veil[1]:atmosphere.veil[0];' in bank
    and bank.index('cf.active=cf.active&&effects.fog&&debug==0&&regionalFogGpu.clouds()&&ensureCloudNoise();')<bank.index('skyTransmittanceFrame=cf.active?atmosphere.veil[1]')
    and w.index('prepareAtmosphereConstants(')<w.index('const bool spellWanted='))
atmosphere=fp.src('world_atmosphere_frame.inl').read_text()
checks['spell depth selects one march and skips frames with no spell consumer']=(
    'if(quality.spellFog&&debug==0)' in atmosphere
    and 'if(a.imported.valid)t0=t1=NorthlightSpellFog::importedOpticalDepth(field,a.imported,eye,to,z);\n                        else if(cloudCandidate' in atmosphere
    and 'else t0=t1=NorthlightSpellFog::opticalDepth(field,m,eye,to,NorthlightSpellFog::RegionalRaySteps,noClouds);' in atmosphere
    and 'const bool spellWanted=quality.spellFog&&effects.fog&&regionalFog.field()&&debug==0&&atmosphere.spellValid;' in w)
# 0.3.199 (fog clouds): lush zones - the camera texel's CPU-only lush flag, smoothed; the field's lush comes from lushZone (forests, grass, Duskwood, STV, Mulgore, Stormwind), outdoors only
rf=fp.src('regional_fog.h').read_text()
checks['cpp: lush at the camera texel, smoothed, unchanged indoors']=(
    'cloudZone(regionalFog.field().get(),context.camera,cloudLush)' in w
    and 'const CloudZone unknown{0, previousLush, false};' in rf
    and 'if (!(tag>0)) return unknown;' in rf and 'field->lush[cell]?1.f:0.f' in rf
    and 'NorthlightFogClouds::smoothDensePair(cloudDenseZone,zone.dense,cloudLush,zone.lush,cloudDt);' in w)
checks['regional fog: lush flag per texel, not in the GPU texel']='out.lush[i]=!indoors&&lushZone(zone);' in rf and 'inline bool lushZone(uint32_t zone){return zone==10||zone==33||zone==215||zone==1519||forestZone(zone)||grassZone(zone);}' in rf and 'static_assert(sizeof(Texel)==16' in rf
checks['cpp: measurement line only on profile-sampled frames']='if(profileSampled())logf("WORLD fog clouds active=%d coverage=%.3f threshold=%.3f height=%.1f speed=%.2f dir=(%.2f %.2f) sigmaMax=%.4f lush=%.2f noiseReady=%d"' in bank

# nothing on the game thread
import os
stream=[source_text(fp.src(name)) for name in ('stream_device.h','stream_proxies.h','game_snapshot.h')]
checks['game thread untouched: no FogClouds / fog_clouds in stream_device.h, stream_proxies.h, game_snapshot.h']=all(not any(name in text for name in ('FogClouds','fog_clouds','fogClouds')) for text in stream)
# review fix: derive() is inactive until the quantile table exists, so the generation request must not depend on cf.active (it never started)
req=[l for l in w.splitlines() if 'fogCloudNoise().request()' in l]
requests=[m.start() for m in re.finditer(re.escape('fogCloudNoise().request()'),w)]
checks['noise request: geometry and fallback paths request before derive, settings/debug gated, never cf.active']=(len(req)==2
    and all('cf.active' not in line and 'quality.fogClouds&&quality.fogCloudDensity&&effects.fog&&debug==0' in line for line in req)
    and requests[0]<w.index('if(jobs)replayJobs_.kick(atmosphereDone,atmosphereJob);')<requests[1]<w.index('if(jobs)replayJobs_.wait(atmosphereDone);else atmosphereWork('))
# game test fix: the banks take the game's fog colour (c26) when it is validated (c25.w), not the near-black ambient*.35 air radiance
checks['colour: cloud ambient is the brighter of the air radiance and the validated game fog colour (never darker than the fog it hides)']=('max(max(AmbientLight.rgb,0)*.35,LegacyFogColor.rgb*LegacyFog.w)*ambientWeight' in h.split('float4 fogClouds(',1)[1].split('\n}\n',1)[0])
# night game test: the banks' colour goes in c25.w/c26 for the cloud pass only and the bank's values come back before the lamp fog
cp=pas
checks['colour: c25/c26 set for the cloud pass from NorthlightFogClouds::colour, restored from the bank (c[25], 2 registers) after it']=(
    'NorthlightFogClouds::colour(c[26],fw>0,c[31][3],cloudColour)' in cp and 'd->SetPixelShaderConstantF(26,colour,1)' in cloud_setup
    and cp.index('fog clouds raymarch')<cp.index('commands.endClouds(c[25],')
    and 'd->SetPixelShaderConstantF(25,fogParameters,2)' in cloud_restore)
# Duskwood/lamp game test: the rain's extra air and the cloud density thin out in dense zones; the lamp glow ignores the clouds
checks['dense zones: scaled dry air + rain extra x denseDamp, cloud density x denseDamp, lamps sigmaAt without clouds']=(
    'const float airFloor=NorthlightAtmosphere::air(c[31][3],airDensity,volumeHeightScale,c[32],c[22][3],wx.airExtinction()*denseDamp);' in w and 'unsigned(std::lround(float(quality.fogCloudDensity)*denseDamp))' in w
    and 'localLights.position[i][2],false,unused);' in w and 'ray.z*t,true,cloudy)' in w and 'if(clouds&&cloudCandidate&&sample.coverage>0' in w)
# lamp glow game test: the glow fades in over the same near ramp as the air, at the ray's closest approach to the light
lf=h.split('float4 LocalFog(',1)[1].split('\n}\n',1)[0]
checks['LocalFog: smooth near ramp at the closest approach (no hard FogRange.x cut of the glow core)']=(
    'float nearGlow=saturate((clamp(-b,t0,t1)-FogRange.x)*FogRange.y);nearGlow*=nearGlow*(3-2*nearGlow);' in lf and 'integral*LocalLightFog[i].x*nearGlow' in lf)

native = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
volume = native.split('AtmosphereDraw DrawAtmosphereVolume(', 1)[1].split('bool DrawRegionalFog(', 1)[0]
native_shader = (fp.SCRIPTS / 'integrations/wowdecomp/shaders/AtmosphereVolume.frag').read_text(encoding='utf-8')
checks['Vulkan cloud lighting uses the proxy ground and air attenuation and HDR radiance cap'] = (
    '(regionalGroundDensity(field, height) + regs.c[59].w)' in native_shader
    and 'float cap = regs.c[19].z;' in native_shader
    and 'constants[19][2] = NorthlightAtmosphere::scatterCeiling(GxVulkanSceneHasHdrHeadroom() && GxGetVulkanHdrSdrWhiteNits() > 0.0f);' in volume
        and 'scatterCeiling(bool hdr, float sdr = .38f)' in fp.src('atmosphere_parameters.h').read_text()
        and 'return hdr ? 64.f : sdr;' in fp.src('atmosphere_parameters.h').read_text())
palette = native.split('void NorthlightVulkan::UpdateAtmosphere(', 1)[1].split('bool NorthlightVulkan::AtmosphereSky(', 1)[0]
orbit = native.split('bool NorthlightVulkan::ApplyCelestialOrbit(', 1)[1].split('void NorthlightVulkan::ApplyCelestialPalette(', 1)[0]
checks['Vulkan Forever palette and orbit remain enabled with atmospheric fog off'] = (
    '(!atmosphericFog && !foreverSky)' in palette
    and 'const bool foreverSky = NorthlightQuality::foreverCelestial(quality);' in palette
    and '!NorthlightQuality::foreverCelestial(quality)' in orbit
    and 'OptionCVars::Bool(atmosphere' not in orbit)
for k,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+k)
sys.exit(0 if all(checks.values()) else 1)
