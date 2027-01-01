#!/usr/bin/env python3
"""Check the lens pass follows weather shelter and pre-UI composition gates."""

from source_units import source_text
from pathlib import Path
root=Path(__file__).resolve().parents[1]
r=source_text(root/'src/proxy/renderer.cpp')
s=(root/'src/water/surface_renderer.h').read_text(encoding='utf-8')
surface=r[r.index('    void surfaceWeather(){'):r.index('    void renderEffects() {')]
assert 'world->weatherSetting()' in surface and 'memoryGuard.surfacesSuspended()' in surface
assert 'weather.kind!=NorthlightWeather::Kind::Rain' in surface and 'weather.kind!=NorthlightWeather::Kind::Snow' in surface and 'weather.blend<=0' in surface
assert 'skyBandSeen' not in surface
assert surface.index('world->supplementalWeatherOutdoors()')<surface.index('if(menuWeather&&exposed)')<surface.index('surface->precipitation(')<surface.index('if(cameraExposed)')<surface.index('surface->lens(')
frame=r[r.index('    void weatherFrame('):r.index('    void logWeatherProbe(')]
assert 'NorthlightWeatherMemory::counts(memoryWanted,memory.valid)' in frame
hotkey=r[r.index('        if(k12&&!key12){'):r.index('        key12=k12;')]
assert 'if(accepted)NorthlightDiagnosticCapture::request(NorthlightDiagnosticCapture::Weather);' in hotkey
assert 'snow?q.snowLens:q.rainLens' in surface and 'snow?q.snowLensStrength:q.rainLensStrength' in surface
assert 'const bool exposed=(cameraWanted||menuWeather)&&world->supplementalWeatherOutdoors();' in surface
assert 'const bool cameraExposed=cameraWanted&&exposed;' in surface and 'nameDepth' in surface
assert 'nameDepth,weather.intensity,snow?world->weatherLensHeat():0.f,float(snow?q.snowLensSize:q.rainLensSize)*.01f,snow||q.rainRivulets!=0,frost,&saved,weatherAudit)' in surface
assert 'if(sand)surface->sandLens(' in surface and 'menuScene&&world->isMenu()&&!sand' in surface
assert 'surface->setMotion(context,unsigned(weather.kind),q,surfaceTime,weather.intensity)' in surface
assert 'snow&&q.snowFrost' in surface and 'q.snowFrostStrength' in surface
assert 'lensState.advance(time,intensity,snow,heat' in s
replay=r[r.index('    void spellReplay(){'):r.index('    // Frame end (finishFrameImpl')]
assert replay.index('spell.replay()')<replay.rindex('surfaceWeather();')
lens=s[s.index('    void lens('):]
assert lens.index('!(visibility>0)')<lens.index('CreatePixelShader')<lens.index('StretchRect')<lens.index('drawParticles(')
assert 'DrawIndexedPrimitiveUP(' in s and 'QuadIndices.data()' in s
assert 'NameMaskCompositeBind protect(d,nameDepth)' in lens and 'D3DRS_COLORWRITEENABLE,7' in lens
# The lens now samples the same 4 x 4 clump atlas as outdoor snow.
assert 'bindArt(1,2)' in lens and 'art[1]?5u:1u' in lens
d11=(root/'src/d3d11/d3d11_weather.h').read_text(encoding='utf-8')
assert 'beads.ambient,1,art[SnowArt].GetAddressOf()' in d11
assert 'D3D11_INPUT_PER_INSTANCE_DATA' in d11 and 'DrawInstanced(4,n,0,0)' in d11
host=(root/'src/vklayer/effect_host.inl').read_text(encoding='utf-8')
material=(root/'src/vklayer/lens_material.glsl').read_text(encoding='utf-8')
assert 'ice+noise+snow' in host and 'data)+ice+noise,kSnowTexels,snow' in host
assert '1024*576+128*128' in material and 'float snowSample' in material
# All four hosts advance the shared drops and export the same signed phase
# for a receding head. Vulkan uploads rows, D3D expands the same particles.
vk=(root/'src/vklayer/lens_weather.inl').read_text(encoding='utf-8')
native=(root/'scripts/integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
for code,advance,draw,option in (
    (lens,'lensState.advance(time,intensity','lensState.particles(','rivulets'),
    (d11,'lens.advance(seconds,weather.intensity','lens.particles(','channels'),
    (vk,'lens.advance(now,intensity','lens.particles(','channels'),
    (native,'lens.advance(now, intensity','lens.particles(','rivulets'),
):
    start=code.index(advance)
    end=code.index(draw,start)
    for call in (start,end):
        assert option in code[call:code.index(';',call)], (advance,draw,option)
native_lens=native.split('void DrawLens(',1)[1].split('pass.blend',1)[0]
assert 'pass.textures[2] = { state.snowArt' in native_lens
assert '#include "surface_effects.hlsl"' in (root/'src/d3d11/d3d11_weather.hlsl').read_text()
for shader in ('shaders/surface_effects.hlsl','src/vklayer/lens_rain.frag'):
    code=(root/shader).read_text(encoding='utf-8')
    assert '#include "rain_lens.hlsli"' in code and '#include "snow_lens.hlsli"' in code
    assert 'snowGlass(' in code
print('PASS shared lens simulation and shaders, shelter, memory guard, pre-UI spell ordering and name masks')
