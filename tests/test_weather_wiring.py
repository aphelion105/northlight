#!/usr/bin/env python3
"""0.3.198 (rain): wiring of the weather detection in renderer.cpp - source checks, no compiler.
The game-facing stream path (stream_device.h, stream_proxies.h, game_snapshot.h) must not know weather exists; Device::SetTexture
stays Guard + unwrap + forward (it is on the generator's DIRECT list: the replay calls ext->SetTexture, never the Device method);
the draw hook's whole cost is one pointer comparison placed before any other work, so it covers both gate paths; textures are noted
with the raw pointer before mirrorResources.wrap replaces it; the frame end feeds the tracker and the world."""

from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import re

r=source_text(fp.src('renderer.cpp'))
checks={}
for name in ('stream_device.h','stream_proxies.h','game_snapshot.h'):
    # game_snapshot.h only records the game's own weather state next to the sky block (weather_memory.h); the texture detection stays out of the stream path
    text='\n'.join(l for l in source_text(fp.src(name)).split('\n') if not(name=='game_snapshot.h' and ('NorthlightWeatherMemory' in l or 'weather_memory.h' in l)))
    checks[f'{name} does not mention weather detection']='weather' not in text.lower()
checks['game_snapshot.h captures the weather memory reader with the injected read function']='NorthlightWeatherMemory::readState(read,memoryWeather);' in fp.src('game_snapshot.h').read_text()
checks['x64 stream records weather through the same reader as direct rendering']=(
    'if(NorthlightWeatherMemory::enabled())NorthlightX64World::readWeather();' in fp.src('game_snapshot.h').read_text()
    and 'memoryWanted?NorthlightX64World::readWeather()' in r
    and 'readWorldWeather(static_cast<bool(*)(uintptr_t,void*,size_t)>(readFrame),worldImage())' in fp.src('world_context_x64.h').read_text())
checks['Device::SetTexture unchanged']=('    HRESULT STDMETHODCALLTYPE SetTexture(DWORD Stage, IDirect3DBaseTexture9* pTexture) override{Guard mirrorLock(mirrorState.gate);return ext->SetTexture(Stage, mirrorResources.unwrap(pTexture));}\n') in r
checks['no weather in any Set*/Get* Device method']=not re.search(r'HRESULT STDMETHODCALLTYPE (Set|Get)\w+\([^\n]*weather',r)

a=r.index('template<class Capture,class Draw> HRESULT drawHook(');b=r.index('    // 0.3.154: blob shadow claim')
hook=r[a:b]
cmp_line='if(weatherDetect.hot&&mirrorState.textureKnown[0]&&mirrorState.textures[0]==weatherDetect.hot){weatherSample.primitives+=count;++weatherSample.draws;nativeRain=weatherDetect.hotKind==NorthlightWeather::Kind::Rain;rainBlend=nativeRain&&world&&world->rainBlendSetting();}'
checks['drawHook: the single comparison, once']=hook.count(cmp_line+' /* 0.3.199 (rain): counted after applied too (the rest of the rain); 0.3.202: no boundary here, the effects run at the UI again */')==1 and hook.count('weatherDetect')==4 and hook.count('weatherSample')==2
checks['drawHook: before the gate split and both preparation paths']=0<=hook.index(cmp_line)<hook.index('if(!frameDrawGates){')<hook.index('prepareDrawImpl(capture,count);')<hook.rindex('prepareDrawImpl(capture,count);') and hook.index(cmp_line)<hook.index('noteFirst')
# 0.3.199 (rain): RainBlend - the override lives in the matched branch (a bool set there), only for Rain and the setting, wraps exactly the game's draw
helper=r[r.index('template<class Draw> HRESULT rainBlendDraw('):r.index('    // One game draw: capture')]
checks['RainBlend: the bool is set only inside the matched branch, for Rain and the setting']=hook.count('rainBlend=nativeRain&&world&&world->rainBlendSetting();')==1 and 'rainBoundary' not in r and cmp_line.split('{',1)[1].count('rainBlend=')==1 and 'bool claimed=false,rainBlend=false,mist=false,nativeRain=false;' in hook
checks['HDR rain identity does not depend on the supplemental weather setting']='return nativeEffectDraw(nativeRain,[&]{return aoActorNativeDraw(draw);});' in hook and 'nativeRain=weatherDetect.hotKind==NorthlightWeather::Kind::Rain;rainBlend=nativeRain&&world&&world->rainBlendSetting();' in cmp_line
checks['RainBlend: both preparation paths share the mist-aware native tail']=hook.count('nameMaskDraw(rainBlend,claimed||mist,nativeDraw)')==1 and hook.count('prepareDrawImpl(capture,count);')==2 and hook.rindex('prepareDrawImpl(capture,count);')<hook.index('nameMaskDraw(rainBlend,claimed||mist,nativeDraw)') and 'blobFaintDraw' not in hook
# 0.3.199 (rain mist): the mist skip is the else branch of the one comparison, gated first by the armed bool; armed only at frame end for rain and RainBlend
mist_line='else if(weatherDetect.mistArmed)mist=mistDraw(count);'
checks['rain mist: the else branch right after the comparison, armed bool first']=hook.count(mist_line)==1 and hook.index(cmp_line)<hook.index(mist_line)<hook.index('if(!frameDrawGates){') and hook[hook.index(cmp_line)+len(cmp_line):hook.index(mist_line)].strip().startswith('/*')
checks['rain mist: armed at frame end only for rain, RainBlend and an active mirror']=r.count('weatherDetect.mistArmed=')==1 and 'weatherDetect.mistArmed=mirrorState.enabled&&st.kind==W::Kind::Rain&&world&&world->rainBlendSetting()&&weatherDetect.mistCount();' in r
checks['rain mist: skipped when stage 0 is a mist texture (known), any blend']='if(!mirrorState.textureKnown[0]){++weatherMistUnknown;return false;}' in r and 'if(!weatherDetect.isMist(mirrorState.textures[0])){' in r
checks['RainBlend: not rain = the plain draw; override sets SrcAlpha/InvSrcAlpha/Add/blend on, inside the draw callback, and restores the previous values after it']=(
    'if(!rain)return blobFaintDraw(claimed,draw);' in helper and 'return blobFaintDraw(claimed,[&]{' in helper
    and all(t in helper for t in ('D3DRS_ALPHABLENDENABLE','D3DRS_SRCBLEND','D3DRS_DESTBLEND','D3DRS_BLENDOP','TRUE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,D3DBLENDOP_ADD'))
    and 0<helper.index('GetRenderState')<helper.index('rainMrtDraw(draw);')<helper.index('prev[i]);') and helper.count('draw()')==0) # 0.3.202 (rain mask MRT): the draw goes through rainMrtDraw
checks['RainBlend: on with Weather=1 (no key of its own)']='bool rainBlendSetting()const{return quality.weather!=0;}' in source_text(fp.src('world_renderer.h')) and 'rainBlend' not in fp.src('quality_settings.h').read_text()
checks['drawHook: no Get*, peek, lock or lookup in the weather lines']=not re.search(r'weather[^\n]*(Get|peek|lock|find|unordered_map|CpuScope)',hook)
checks['drawHook: no gateFrame weather branch; the probe sits in prepareDrawImpl\'s existing gateFrame branch']='weatherProbeDraw' not in hook and 'gateFrame' not in hook.split(cmp_line)[0] and 'if(gateFrame){++gateCounts.prep;weatherProbeDraw(count);}' in r

start=r.index('STDMETHODCALLTYPE CreateTexture(')
ct=r[start:r.index('STDMETHODCALLTYPE CreateVolumeTexture(',start)]
note='weatherDetect.noteCreate(static_cast<IDirect3DBaseTexture9*>(*ppTexture),Width,Height,Levels,Format)'
checks['CreateTexture: noteCreate with the raw pointer before wrap']=(
    ct.index('ext->CreateTexture(')<ct.index('if(SUCCEEDED(hr))')<ct.index(note)<ct.index('mirrorResources.wrap(ppTexture)'))
for m,p in (('CreateVolumeTexture','ppVolumeTexture'),('CreateCubeTexture','ppCubeTexture')):
    l=next(l for l in r.split('\n') if f'STDMETHODCALLTYPE {m}(' in l)
    checks[f'{m}: forget before wrap']=f'weatherDetect.forget(static_cast<IDirect3DBaseTexture9*>(*{p}))' in l and l.index('forget')<l.index(f'mirrorResources.wrap({p})')
reset=r[r.index('STDMETHODCALLTYPE Reset('):r.index('    // Frame boundary only (after clearFrame())')]
checks['Reset clears the detector']='weatherDetect.reset();' in reset
s0=r.index('    void finishFrameImpl() {');fin=r[s0:r.index('HRESULT STDMETHODCALLTYPE Present(',s0)]
checks['finishFrameImpl calls weatherFrame before the next frame is latched']=0<fin.index('weatherFrame(sampleFrame);')<fin.index('++frame;')
wf=r[r.index('    void weatherFrame('):r.index('    void logWeatherProbe(')]
checks['weatherFrame: tracker, world, rotate, mirror-off']=all(s in wf for s in ('weatherTracker.frame(weatherSample,','world->setWeather(st)','weatherDetect.endFrame(counted)','weatherDetect.setOff(true)','WEATHER detect=off (mirror inactive)'))
checks['DRAWGATE line carries weatherDraws/weatherPrims']='weatherDraws=%u weatherPrims=%u' in r and 'weatherSample.draws,weatherSample.primitives)' in r
w=source_text(fp.src('world_renderer.h'))
checks['WorldRenderer: native weather and active view weather have separate ownership']=all(s in w for s in (
    'NorthlightWeather::State weatherState{},worldWeatherState{};',
    'void setWeather(const NorthlightWeather::State& s){worldWeatherState=s;if(!menuDomain)weatherState=s;}',
    'const NorthlightWeather::State& weather()const{return weatherState;}'))
# 0.3.202 (rain): the rain boundary is gone (the UI boundary is the only one again); the rain mask replaces it
pdi=r[r.index('template<class Capture> void prepareDrawImpl('):r.index('    // Terrain draws run with the game')]
checks['no rain boundary: only guarded fixed-function UI can apply effects in prepareDrawImpl']=('rainBoundary' not in r and 'kind=rain' not in r and 'IDirect3DBaseTexture9* stage0=nullptr' not in pdi and 'ext->GetTexture(0,&stage0)' not in pdi and pdi.count('renderEffects();')==1 and '(terrain||skySeen)&&fixedUiGeometry()' in pdi and '&&hdrUiInputs()){' in pdi)
branch=helper[helper.index('return blobFaintDraw(claimed,[&]{'):]
# 0.3.202 (rain mask MRT): the mask is written by the rain draw itself (render target 1); no second draw, no scrub draw, no RT0 swap per draw
checks['rain mask MRT: the rain branch makes ONE draw through rainMrtDraw, between the blend setup and its restore; no second draw call, no rainMaskPass/rainScrubDraw anywhere']=(
    branch.count('rainMrtDraw(draw)')==1 and branch.count('draw()')==0 and branch.index('ext->SetRenderState(types[i],want[i])')<branch.index('const HRESULT hr=rainMrtDraw(draw);')<branch.index('prev[i]);')
    and 'rainMrtDraw' not in helper.split('return blobFaintDraw(claimed,[&]{')[0] and 'rainMaskPass' not in r and 'rainScrub' not in r.replace('rainScrubPS','').replace('kRainScrubShader','') and 'rainMaskScrub' not in r)
mrt=r[r.index('template<class Draw> HRESULT rainMrtDraw('):r.index('IDirect3DTexture9* rainMaskPrepare(')]
checks['rain mask MRT: rainMrtDraw: begin and end inside extensionWork("rain mask"), the draw once between them, unbound before a plain draw, counted only on success']=(
    mrt.count('draw()')==2 and mrt.count('extensionWork("rain mask"')==2 and 'masked=rainMrtBegin()' in mrt and 'if(!masked){rainMrtUnbind();return draw();}' in mrt and mrt.index('rainMrtBegin()')<mrt.index('const HRESULT hr=draw();')<mrt.index('rainMrtEnd()')
    and 'if(SUCCEEDED(hr)){rainMaskDrawn=true;++rainMaskDraws;}' in mrt)
bg=r[r.index('bool rainMrtBegin(){'):r.index('void rainMrtEnd(){')]
checks['rain mask MRT: eligibility (not applied, terrain, enabled, not failed, world, mask not failed), cached per frame; caps once; no game VS or PS; the exact stage setup']=(
    'if(applied||!terrain||!enabled||failed||!world||rainMaskFailed||!width||!height){rainMrtUnbind();return false;}' in bg and 'if(!rainMaskFrame){rainMaskFrame=true;rainMaskOk=rainMaskEligible();}' in bg and 'if(!rainCapsChecked)rainMaskCaps();' in bg
    and all(t in bg for t in ('if(vsBound&&(vsModel<1||vsModel>2))why|=4;','if(psBound)why|=8;','st[0]==D3DTOP_MODULATE&&st[1]==D3DTA_TEXTURE&&arg2&&st[3]==D3DTOP_MODULATE&&st[4]==D3DTA_TEXTURE&&alphaArg2&&st[6]==D3DTOP_DISABLE&&st[7]==0&&st[8]==D3DTTFF_DISABLE&&spec==FALSE',
        'st[2]==D3DTA_DIFFUSE||st[2]==D3DTA_CURRENT','st[5]==D3DTA_DIFFUSE||st[5]==D3DTA_CURRENT','D3DRS_SPECULARENABLE','ext->peekVertexShader(v)','vsMajor.find(v)','ext->peekPixelShader(p)')))
checks['rain mask MRT: RT1 and the optional RT2 write masks are saved with Get, set after the RT1 bind and restored in rainMrtEnd with the pixel shader back to none; RT0 blends as RainBlend (colour and alpha)']=(
    'types[]={D3DRS_COLORWRITEENABLE1,D3DRS_COLORWRITEENABLE2};' in bg and 'want[]={D3DCOLORWRITEENABLE_RED,' in bg and 'D3DRS_SEPARATEALPHABLENDENABLE' not in bg and 'BLENDOPALPHA' not in bg
    and 'ext->GetRenderState(types[i],&rainMrtPrev[i])' in bg and 'ext->SetPixelShader(rainColorBound?rainColorPS:rainMrtPS);' in bg and bg.index('ext->SetRenderTarget(1,maskTarget)')<bg.index('ext->SetRenderState(types[i],want[i])')<bg.index('ext->SetPixelShader(rainColorBound?rainColorPS:rainMrtPS)')
    and 'ext->SetRenderState(types[i],rainMrtPrev[i])' in r and 'ext->SetPixelShader(nullptr);' in r[r.index('void rainMrtEnd(){'):r.index('template<class Draw> HRESULT rainMrtDraw(')])
checks['rain mask MRT: RT1 binds once per run (rainMrtRuns), lazily unbound by rainMrtUnbind; a skip unbinds, counts and logs the first reason once']=(
    'else if(!rainMrtBound){' in bg and 'rainMrtBound=true;++rainMrtRuns;' in bg and 'void rainMrtUnbind(){\n        bool done=false;if(water&&water->isMrtBound()){water->unbindMrt();done=true;}\n        if(rainColorBound){ext->SetRenderTarget(2,nullptr);rainColorBound=false;}\n        if(rainMrtBound){if(!done)ext->SetRenderTarget(1,nullptr);rainMrtBound=false;}\n    }' in r
    and 'rainMrtUnbind();rainColorCurrent=false;++rainMaskSkips;' in bg and 'if(!rainSkipLogged){rainSkipLogged=true;logf("WEATHER rain mask skip: reason=%u vs=%d vsModel=%u ps=%d stage0 color=%ld(%ld,%ld) alpha=%ld(%ld,%ld) stage1 color=%ld texcoord=%ld texTransform=%ld specular=%lu"' in bg)
el=r[r.index('bool rainMaskEligible()'):r.index('void rainMaskCaps()')]
checks['rain mask: eligible only at the effect size, depth type AND quality equal the RT (no depth: the RT values), the RT type/quality are kept for creation, skip log carries depthMs']=('rd.Width==width&&rd.Height==height' in el and 'MultiSampleType==D3DMULTISAMPLE_NONE' not in el and 'ok=dd.MultiSampleType==rd.MultiSampleType&&dd.MultiSampleQuality==rd.MultiSampleQuality;' in el and 'GetDepthStencilSurface' in el
    and 'dd.MultiSampleType=rd.MultiSampleType;dd.MultiSampleQuality=rd.MultiSampleQuality;' in el and 'rainMaskWantType=rd.MultiSampleType;rainMaskWantQuality=rd.MultiSampleQuality;' in el and 'ms=%u depthMs=%u' in el)
caps=r[r.index('void rainMaskCaps()'):r.index('bool rainMaskCreate()')]
checks['rain mask MRT: caps checked once (2 RTs, independent write masks, separate alpha blend, ps_2_0), disabled with one log naming them']=(
    'caps.NumSimultaneousRTs>=2' in caps and 'D3DPMISCCAPS_INDEPENDENTWRITEMASKS' in caps and 'D3DPMISCCAPS_SEPARATEALPHABLEND' not in caps and 'D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING' in caps and 'caps.PixelShaderVersion>=D3DPS_VERSION(2,0)' in caps and 'rainCapsChecked=true;' in caps and 'logf("WEATHER rain mask disabled: caps' in caps)
cr=r[r.index('bool rainMaskCreate()'):r.index('bool rainMaskClearSwap(')]
checks['rain mask: created lazily at the effect size, failure logged once and disables the mask only (target, rain depth in the snapshot format, both shaders)']=('D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&rainMask' in r and 'rainMaskFailed=true;logf("WEATHER rain mask disabled' in r and 'if(!rainMaskSurface&&!rainMaskCreate())why|=64;' in bg
    and 'depthSnapshotUsage(),depthSnapshotFormat,D3DPOOL_DEFAULT,&rainDepth' in cr and 'CreatePixelShader(kRainMaskMrtShader,&rainMrtPS)' in cr and 'CreatePixelShader(kRainScrubShader,&rainScrubPS)' in cr and 'drop(rainDepth);drop(rainMrtPS);drop(rainScrubPS);rainMaskFailed=true;' in cr)
res=r[r.index('    bool resources(UINT w, UINT h, D3DFORMAT format,'):]
res=res[:res.index('\n    }\n')]
checks['depth snapshot: DF24 only on single-sample packaged DXVK (3.1.1 and 2.7.1) with the world depth known; an unknown depth keeps the current format; a refused DF24 falls back to INTZ for the session']=(
    "!worldDepthDescKnown&&depthSnapshotFormat!=D3DFMT_UNKNOWN?depthSnapshotFormat" in res
    and ":NorthlightBackend::isPackagedDxvk(selectedBackend)&&!df24Refused&&worldDepthDescKnown&&worldDepthDesc.MultiSampleType==D3DMULTISAMPLE_NONE?df24:intz;" in res
    and "if (FAILED(hr) && depthSnapshotFormat==df24) {" in res and "df24Refused=true;depthSnapshotFormat=intz;" in res
    and res.index("df24Refused=true;depthSnapshotFormat=intz;")<res.index('if (error(hr, "depth snapshot texture")) return false;'))
checks['direct INTZ sampling: scene and rain depth snapshots use R32F render targets'] = (
    'depthFormat=nativeDepthSampling?D3DFMT_R32F:' in res
    and 'depthSnapshotFormat==D3DFMT_R32F?D3DUSAGE_RENDERTARGET:D3DUSAGE_DEPTHSTENCIL' in r
    and 'CreateTexture(w, h, 1, depthSnapshotUsage(), depthSnapshotFormat' in res)
checks['rain mask: MSAA twin via CreateRenderTarget with the wanted type/quality only when not NONE, all dropped on failure, type/quality stored; draw target is the twin else the texture surface; recreated on a type/quality change']=(
    'rainMaskWantType!=D3DMULTISAMPLE_NONE' in cr and 'CreateRenderTarget(width,height,D3DFMT_A8R8G8B8,rainMaskWantType,rainMaskWantQuality,FALSE,&rainMaskMS,nullptr)' in cr and 'drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);rainMaskFailed=true;' in cr and 'ms=%u' in cr and 'rainMaskMsType=rainMaskWantType;rainMaskMsQuality=rainMaskWantQuality;' in cr
    and 'maskTarget=rainMaskMS?rainMaskMS:rainMaskSurface;' in bg and 'rainMaskMsType!=rainMaskWantType||rainMaskMsQuality!=rainMaskWantQuality' in bg)
st=r[r.index('bool rainMaskStart('):r.index('bool rainMrtBegin(){')]
checks['rain mask MRT: the frame start (once, before RT1 is bound): the bound depth must be worldDepth, ONE depth snapshot into rainDepth (non-fatal), then ColorFill of the mask target, the RT0-swap clear only if ColorFill fails']=(
    'rainMaskCleared=true;rainDepthOk=rainColorCurrent=false;' in st and 'bound==worldDepth' in st and st.count('resolveDepthInto(rainDepth,false)')==1 and 'ExtensionDevice::RawScope raw(*ext);' in st
    and 'if(FAILED(ext->ColorFill(maskTarget,nullptr,0))&&!rainMaskClearSwap(maskTarget))return false;' in st and st.index('resolveDepthInto')<st.index('ColorFill')<st.index('rainDepthOk=true')
    and 'if(!rainMaskCleared&&!rainMaskStart(maskTarget))why|=32;' in bg and bg.index('rainMaskStart(maskTarget)')<bg.index('ext->SetRenderTarget(1,maskTarget)'))
sw=r[r.index('bool rainMaskClearSwap('):r.index('bool rainMaskStart(')]
checks['rain mask MRT: the swap clear (fallback) keeps the old rules: RT, viewport and scissor saved and restored, scissor test off for the Clear, the whole target']=(
    'GetRenderTarget(0,&gameRT)' in sw and 'ext->GetViewport(&vp)' in sw and sw.index('SetRenderTarget(0,maskTarget)')<sw.index('Clear(')<sw.index('SetRenderTarget(0,gameRT)') and 'D3DRS_SCISSORTESTENABLE,FALSE' in sw and sw.count('Clear(')==1
    and 'ext->SetViewport(&vp);if(scissorKnown)ext->SetScissorRect(&scissor);drop(gameRT);' in sw)
rd=r[r.index('bool resolveDepth() {'):r.index('HRESULT quad(UINT w')]
checks['resolveDepth: the same RESZ code serves depthTex (fatal) and rainDepth (non-fatal); RT1 unbound first; captured set only for depthTex']=(
    'resolveDepthInto(depthTex, true)' in rd and 'bool resolveDepthInto(IDirect3DTexture9* target, bool fatal) {\n        rainMrtUnbind();' in rd and rd.count('captured = true; return true;')==1
    and rd.index('resolveDepthInto(depthTex, true)')<rd.index('captured = true;')<rd.index('bool resolveDepthInto(')<rd.index('NorthlightSceneDepth::copy('))
rr=r[r.index('    void releaseResources(bool preserveCaptureSources=false) {'):r.index('    bool error(HRESULT hr')]
rs=r[r.index('    bool resources(UINT w'):r.index('    // Swap chain 0')]
checks['rain mask: dropped in releaseResources (RT1 unbound first, failed flag reset, shaders and rain depth too) and on a size change']=('rainMrtUnbind();stateBlocks.clear();' in rr and 'drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);drop(rainDepth);releaseRainColor();rainMaskFailed=false;' in rr and 'drop(rainMrtPS);drop(rainScrubPS);' in rr and 'drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);drop(rainDepth);' in rs.split('captured=false;')[1].split('}')[0])
clear=r[r.index('    void clearFrame() {'):r.index('    void releaseResources(')]
checks['rain mask: clearFrame unbinds RT1 before resetting the per-frame flags']=(
    clear.index('rainMrtUnbind();') < clear.index('terrain = captured = applied = projectionValid = skySeen = menuScene = false;')
    < clear.index('rainMaskCleared=rainMaskDrawn=rainMaskFrame=rainMaskOk=rainDepthOk=false;'))
pr=r[r.index('IDirect3DTexture9* rainMaskPrepare('):r.index('IDirect3DTexture9* packRainForeground(')]
effects=r[r.index('void renderEffects()'):r.index('/* The guards of every mask decision')]
checks['rain scrub: Tideglass uses the prepared mask to preserve native rain over liquid']=(
    r.count('rainMaskPrepare(')==2 and 'IDirect3DTexture9* rainMaskTex=world&&debugMode==0&&!normalsView&&!ssaoView?rainMaskPrepare(atmosphereAudit?&*atmosphereAudit:nullptr):nullptr;' in effects
    and effects.index('rainMaskPrepare(')<effects.index('snapshotTideglassRain(saved.targets[0],rainMaskTex)')
    <effects.index('cooperativeWater.CompositeSurfaces(depthTex,worldDepth)')
    <effects.index('restoreTideglassLayers(saved.targets[0],liquidForeground,liquidShaded?liquidMask:nullptr,')<effects.index('const bool rendered=world->render(outputTarget,')
    and 'deferredLayers&&cooperativeWater.SurfaceStatus(status)' in effects
    and 'setRainMask' not in effects)
checks['rain scrub: RT1 unbound, MSAA twin resolved by StretchRect (failure: nullptr and a one-shot log), ONE full-screen quad into the mask texture with depthTex (s0) and rainDepth (s1) POINT, alpha-only write, own SavedState']=(
    'audit=nullptr){\n        rainMrtUnbind();' in pr and 'if(!rainMaskDrawn||!rainDepthOk||' in pr and 'ext->StretchRect(rainMaskMS,nullptr,rainMaskSurface,nullptr,D3DTEXF_NONE)' in pr and 'rainMaskResolveHr=rh;' in pr and 'bindingSkip("RainScrub","resolve-failed")' in pr
    and 'SavedState scrub(ext,&stateBlocks);' in pr and 'effectState();' in pr and 'ext->SetRenderTarget(0,rainMaskSurface)' in pr and 'ext->SetTexture(0,depthTex);ext->SetTexture(1,rainDepth);' in pr
    and 'D3DSAMP_MINFILTER,D3DTEXF_POINT' in pr and 'D3DSAMP_MAGFILTER,D3DTEXF_POINT' in pr and 'ext->SetPixelShader(rainScrubPS);' in pr and 'D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_RED' in pr and pr.count('quad(width,height)')==1
    and 'if(FAILED(rainMaskResolveHr)&&!rainMaskResolveLogged){rainMaskResolveLogged=true;logf("WEATHER rain mask resolve failed HRESULT' in r)
# every device operation that could draw, clear, copy or change targets runs rainMrtUnbind() first
def method(name):
    i=r.index('HRESULT STDMETHODCALLTYPE '+name+'(');return r[i:r.index('\n    HRESULT STDMETHODCALLTYPE ',i+1)]
for name in ('UpdateSurface','UpdateTexture','GetRenderTargetData','StretchRect','ColorFill'):
    m=method(name);checks[f'rain mask MRT: Device::{name} unbinds RT1 before the call']=('rainMrtUnbind();' in m and m.index('rainMrtUnbind();')<m.index('ext->'+name))
cl=r[r.index('HRESULT STDMETHODCALLTYPE Clear('):r.index('HRESULT STDMETHODCALLTYPE CreateVertexBuffer(')]
checks['rain mask MRT: Device::Clear unbinds RT1 first (before the Z resolve and the real Clear)']=('rainMrtUnbind();' in cl and cl.index('rainMrtUnbind();')<cl.index('resolveDepth()')<cl.index('ext->Clear('))
def dmethod(name):  # the whole Device method, up to the next one (a fixed span broke whenever a line grew)
    i=r.index('HRESULT STDMETHODCALLTYPE '+name+'(',r.index('class Device final'));return r[i:r.index('\n    HRESULT STDMETHODCALLTYPE ',i+1)]
rst=dmethod('Reset');pre=dmethod('Present');es=dmethod('EndScene')
checks['rain mask MRT: Reset, Present and EndScene unbind first; finishFrame (also SwapChain::Present) unbinds before the extension work']=(
    'rainMrtUnbind();' in rst and rst.index('rainMrtUnbind();')<rst.index('releaseResources(true);')<rst.index('ext->Reset(')  # RT1 unbound before the resources and the real Reset go
    and 'rainMrtUnbind();' in pre and pre.index('rainMrtUnbind();')<pre.index('finishFrame()') and 'rainMrtUnbind();' in es and es.index('rainMrtUnbind();')<es.index('GuardedMirrorDevice::EndScene()')
    and 'void finishFrame(bool implicitChain=true) {\n        Guard mirrorLock(mirrorState.gate);\n        rainMrtUnbind();' in r and 'finishDeviceFrame(owner,primary);' in r)
checks['rain mask MRT: renderEffects unbinds before its first device work; drawHook unbinds for every draw that is not a rain draw, before any capture or effect work']=(
    'rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */\n        ExtensionDevice::RawScope rawEffects(*ext);' in r and 'if(rainMrtBound&&!rainBlend)rainMrtUnbind();' in hook and hook.index('if(rainMrtBound&&!rainBlend)rainMrtUnbind();')<hook.index('if(!frameDrawGates){')<hook.index('prepareDrawImpl(capture,count);'))
depth_set=dmethod('SetDepthStencilSurface')
checks['rain mask MRT: logical HDR mapping stays on the Device, depth changes invalidate queries and forward the original surface']=(
    'if(hdr.active&&RenderTargetIndex==0&&target==hdrLegacyBack)target=hdrUiPhase?hdrPresentBack:hdrWorldBack();const HRESULT hr=ext->SetRenderTarget(RenderTargetIndex,target);if(SUCCEEDED(hr)&&RenderTargetIndex==0)skyLayers.targetSet(reinterpret_cast<std::uintptr_t>(target));return hr;' in r
    and 'auto* surface=mirrorResources.unwrap(pNewZStencil);' in depth_set
    and 'if(surface!=worldDepth)earlyCrowd.invalidate();' in depth_set
    and 'return ext->SetDepthStencilSurface(surface);' in depth_set
    and depth_set.count('surface=')==1)
pdi_=r[r.index('template<class Capture> void prepareDrawImpl('):r.index('    // Terrain draws run with the game')]
checks['rain mask: no scrub left in prepareDrawImpl or the hook']=('rainScrubDraw' not in pdi_ and 'rainScrubDraw' not in hook)
imported_fog=fp.src('world_atmospheric_fog.inl').read_text()
imported_bank=fp.src('imported_fog_bank.h').read_text()
checks['imported fog softens storm shadows and keeps cloud shading in sync with direct light']=(
    '1.f-in.weather.shadowSoften()' in imported_fog
    and 'NorthlightImportedFog::base(in.imported,farZ,0.f,in.weather.rain,ground,shadowGain,importedNoise,importedBase);' in imported_fog
    and 'bank[9][layer]*=shadowGain' in imported_bank
    and 'volumeHash(&in.weather.fog,sizeof in.weather.fog)' in imported_fog
    and 'NorthlightImportedFog::source(' in imported_fog and 'transmission,importedConstants);' in imported_fog
    and 'bank[11][3]=godrays?directGain(palette,source,clockOnly,sourceWeight,underwaterScale,transmission):0.f;' in imported_bank
    and 'return gain*transmission;' in imported_bank
    and 'bank[9][layer]*=transmission' not in imported_bank)
compositor=fp.src('world_composite.h').read_text()
checks['rain mask: WEATHER counters stay independent of the water-only s13 binding']=(
    'rainMask=%u rainMrtRuns=%u rainMaskSkips=%u' in r and 'rainMaskScrub' not in r
    and 'setRainMask' not in w
    and re.findall(r'SetTexture\(\s*13\s*,\s*([^)]+)\)',compositor)==['in.waterDiffuse','nullptr']
    and compositor.index('if(waterActive){') < compositor.index('SetTexture(13,in.waterDiffuse)')
    < compositor.index('if(in.waterDiffuse)d->SetTexture(13,nullptr);'))
st=r[r.index('bool rainMaskStart(IDirect3DSurface9* maskTarget){'):r.index('bool rainMrtBegin(){')]
checks['rain mask: after the depth snapshot the mirror relearns stage 0 from the device, so the frame\'s later rain draws still match the rain texture']=(
    'snapped=resolveDepthInto(rainDepth,false);}' in st and st.index('resolveDepthInto(rainDepth,false)')<st.index('{IDirect3DBaseTexture9* stage0=nullptr;if(SUCCEEDED(ext->GetTexture(0,&stage0)))drop(stage0);}')<st.index('if(!snapped)return false;'))
# Render target 1 stays bound across consecutive rain draws only: a game target change unbinds it first (rain or water owner),
# so the mask never meets another render target 0 or depth, and a render target 1 the game binds itself is not dropped later.
for name in ('SetRenderTarget', 'SetDepthStencilSurface'):
    body=dmethod(name)
    checks[f'rain mask: {name} unbinds render target 1 unconditionally, before the device call']=(
        '{Guard mirrorLock(mirrorState.gate);rainMrtUnbind();' in body and body.index('rainMrtUnbind();')<body.index('ext->'+name+'('))
native = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
glue = native.split('diff --git a/WoW/Source/Glue/CSimpleModelFFX.cpp ', 1)[1].split('\ndiff --git ', 1)[0]
menu = native.split('void NorthlightVulkan::DrawMenuWeatherLens() {', 1)[1].split('void NorthlightVulkan::DrawBloom()', 1)[0]
checks['Vulkan login snow lens composes after native FFX and before the HDR/UI boundary'] = (
    glue.index('FFX::Finish();') < glue.index('NorthlightVulkan::DrawMenuWeatherLens();') <
    glue.index('NorthlightVulkan::CaptureHdrWorld(model->m_model);'))
checks['Vulkan login snow lens reuses the weather pass with its own animation history'] = (
    'std::exchange(menuLensFrame, std::nullopt)' in menu and 'static NorthlightWeatherLens::State lens;' in menu and
    'DrawLens(frame->weather, LensStrengthFor(frame->weather.kind), lens, motion.flow' in menu)
for k,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+k)
sys.exit(0 if all(checks.values()) else 1)
