#!/usr/bin/env python3
"""0.3.198 (rain): wiring of the weather couplings - source checks, no compiler.
The new shader constants live in c59.zw (LocalLightFog[0].zw: only .x of c59..c66 is read anywhere) and are documented in the register
block; c23 (LightCenter, copied from the camera) and GridInfo.z (a divisor in LocalDirect and smoothRemoval) are untouched; the CPU copy of
the air extinction (sigmaAt) mirrors the shader's; the lighting alpha and the baseline alpha keep the true visibility; no new pass is added
to render() beyond the fog-cloud pass; every coupling multiplies by a gain that is exactly 1 (or adds exactly 0) without weather; the settings reach the derivation."""

from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from scripts.shaders.shader_sources import world_source_text
import re

w=fp.src('world_renderer.h').read_text()
atmosphere=fp.src('world_atmosphere_frame.inl').read_text()
bank=fp.src('world_frame_constants.inl').read_text()
h=world_source_text(fp.SHADERS/'world_effects.hlsl')
hz=fp.src('horizon_haze.h').read_text()
dr=fp.src('celestial_disc_renderer.h').read_text()
rc=source_text(fp.src('renderer.cpp'))
we=fp.src('weather_effects.h').read_text()
checks={}

# c59.zw
checks['hlsl: WeatherInfo at c59, documented (z shadows, w air extinction), LocalLightFog still read only through .x']=(
    'float4 WeatherInfo : register(c59);' in h and 'z direct shadow softening (WorldLighting), w the shared air extinction' in h
    and 'free: only .x is read' in h and re.findall(r'LocalLightFog\[[^\]]*\]\.(\w+)',re.sub(r'//[^\n]*','',h))==['x'] and 'LocalLightFog[i].x' in h)
checks['hlsl: exact shared register layout, including fog height and actor coverage']=(
    re.findall(r'register\(c6[0-6]\)',h)==['register(c66)','register(c60)','register(c64)','register(c64)','register(c66)','register(c65)','register(c64)']
    and h.count('register(c59)')==2
    and 'float4 FogActorBounds : register(c66);' in h and 'float4 FogHeightControl : register(c65);' in h)
checks['hlsl: WorldLighting and WorldFog read WeatherInfo (z, w)']=all(
    ('WeatherInfo.'+c) in h for c in 'zw') and len(re.findall(r'WeatherInfo\.x',h))==0
checks['cpp: c59.zw weather writes and exact existing fog-bank access']=('c[59][2]=std::max(wx.shadowSoften(),1.f-underwaterFade.scale());' in bank and 'c[59][3]=airFloor;' in bank and 'c[59][0]' not in w+bank and 'c[59][1]' not in w+bank and set(re.findall(r'c\[(6[0-6])\]',w+bank))=={'60','62','64','65','66'})
checks['cpp: c23 untouched']=(w+bank).count('memcpy(c[23],context.camera,12);')==1 and 'c[23][' not in w+bank
checks['cpp: GridInfo.z uses shadow strength and the regional appearance adjustment']=(
    re.findall(r'c\[20\]\[2\]=[^;]*;',w+bank)==[
        'c[20][2]=NorthlightDirectionalShadow::receiverGain(quality.shadowStrength);',
        'c[20][2]=std::min(1.f,c[20][2]*(1.f+look[3]));'] and
    'const auto look=NorthlightCelestialProfiles::appearance(volumePalette,horizonHazeState.color,effects.fog,appearanceTime());' in bank)
# identity at zero weather
checks['cpp: every coupling is a gain (x1) or an addend (+0) from the one derived Frame']=all(s in w+bank+atmosphere for s in (
    'const auto wx=weatherEffects();','NorthlightAtmosphere::lampRow(c[58],gains.fog,wx.lampFogGain(),quality.pointLightFogScatter,hdr);','c[18][3]+=wx.ambientLift();',
    'c[21][1]=NorthlightAtmosphere::ShaftGain*wx.shaftGain();','return quality.godrays?NorthlightAtmosphere::ShaftGain*volumePalette.fogGain[source]*wx.shaftGain():0.f;','hazeLift,wx.hazeTauScale());','const float airFloor=NorthlightAtmosphere::air(c[31][3],airDensity,volumeHeightScale,c[32],c[22][3],wx.airExtinction()*denseDamp);'))
checks['cpp: no other 1.2f volume gain site']=(w+bank).count('c[21][1]=')==2
checks['haze: tauScale defaults to 1 and multiplies the optical depth only']=('float tauScale=1.f)' in hz and '*.01f*scale*(std::isfinite(tauScale)&&tauScale>0?tauScale:1.f);' in hz)
checks['hlsl: WorldFog takes the air floor from c59.w (the old literal .0017 moved into the constant)']=('airBase=WeatherInfo.w+airBase*saturate(mad(field.w,1.6,-1));' in h and '.0017+airBase' not in h)
checks['cpp: shared medium consumes the same weather airFloor']=('worldMedium(c,airFloor);' in atmosphere and 'NorthlightSpellFog::sigma(field,medium,lx,ly,lz,sample)' in atmosphere and '.0017f+airBase' not in atmosphere and atmosphere.index('const float airFloor=')<atmosphere.index('auto sigmaAt='))
# shadows
lt=h[h.index('LightingOutput worldLightingValue('):h.index('// Second pass to the same FP16 lighting buffer')]
checks['hlsl WorldLighting: only the direct replacement is softened, behind a branch that is off when dry']=(
    'if(shadows&&WeatherInfo.z>0){moonShadow=lerp(1,shadow,1-WeatherInfo.z);sunVisibility=lerp(1,shadow,GridInfo.z*(1-WeatherInfo.z));}' in lt
    and 'float3 moon=DirectLight.rgb*saturate(dot(detailNormal,SunDirection.xyz))*moonShadow;' in lt and 'float3 sun=DirectLight.rgb*saturate(dot(detailNormal,LegacyDirection.xyz))*sunVisibility;' in lt)
checks['hlsl WorldLighting: correction.a and baseline.a keep the true visibility']=(
    'o.correction=float4(replacement-painted,lerp(visibility,shadow,SunDirection.w)*SourcePolicy.y);' in lt
    and 'o.baseline=float4(max(old+AmbientLight.rgb,.15),known?lerp(lampVisibility,lampShadow,SunDirection.w):-1);' in lt and 'float visibility=lerp(1,shadow,GridInfo.z);' in lt)
checks['hlsl: GridInfo.z still the divisor of the removal']=('/GridInfo.z' in h and 'max(GridInfo.z,.001)' in h)
checks['hlsl: c24.y (softness) still unread']='PassInfo.y' not in h.replace('softness,debug','')
# Include the common receiver and both separate GI entry points.
gi=h[h.index('float4 coveredProbeIrradiance('):h.index('LightingOutput worldLightingValue(')]+h[h.index('GIOutput worldGIReceiver('):h.index('// Four POINT reads work')]
checks['Both GI passes are independent of weather']='WeatherInfo' not in gi and 'GIOutput WorldGI(' in gi and 'GIOutput WorldGIDetail(' in gi
checks['hlsl: no WorldWet shader; WeatherInfo.y only the fog clouds\' folded bank top (0.3.199 optimisation)']='WorldWet' not in h and h.count('WeatherInfo.y')==1 and 'mad(nL,CloudInfo[2].z,WeatherInfo.y)' in h
checks['weather scalars remain CPU-only and precipitation stays native in the world']=(
    'quad(' not in we and 'CreatePixelShader' not in we and 'wetPS' not in w and 'precipitationRoof(' not in rc+w
    and 'snapshot.nativePrecipitation=!world->isMenu();' in rc
    and 'const bool menuWeather=menuScene&&world->isMenu()&&!sand;' in rc
    and rc.count('surface->precipitation(')==1
    and re.search(r'if\(menuWeather&&exposed\)\{[^}]*surface->precipitation\(', rc) is not None)
# disc and veil
checks['discs: gain atomic, default 1, opacity and glare weights only, veil inherits']=(
    'std::atomic<float> weatherGain{1.f};' in dr and 'NorthlightCelestialDisc::discRows(c,disc);' in dr and 'if(!glare)c[9][3]*=weatherGain.load(std::memory_order_relaxed);' in dr
    and 'c[12][2]*=gain;c[47][3]*=gain;' in dr and 'veilStrength(c[9][3],1,hazeAtSun,skyTransmittance)' in dr)
checks['renderer.cpp: the gain is set once per frame next to the disc render, from the world']='celestialDiscs->setWeatherGain(world->weatherEffects().discGain()*world->underwaterScale());' in rc and rc.count('setWeatherGain')==1
# settings
checks['WorldRenderer: settings accessors and the derived frame']=all(s in w for s in ('unsigned weatherSetting()const{return quality.weather;}','unsigned rainFogSetting()const{return quality.rainFog;}',
    'derive(weatherState,quality.weather,quality.rainFog)')) and 'rainWetness' not in w
checks['weather_effects.h: coefficient table']=all(s in we for s in ('kSnowFog=0.6f','kHazeTau=0.75f','kAirExtinction=0.0012f','kShafts=0.75f','kDisc=0.85f','kShadowSoften=0.5f','kLampFog=0.f','kAmbientLift=0.25f'))
checks['probe radiance is not touched (no GI re-solve: skyRadiance sites as before)']='skyRadiance' not in we and w.count('skyRadiance')==3
for k,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+k)
sys.exit(0 if all(checks.values()) else 1)
