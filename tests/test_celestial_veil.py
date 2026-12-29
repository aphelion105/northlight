#!/usr/bin/env python3
# northlight-test: requires=zig
"""veil over geometry and the sun glow: native CPU policy and recorded draw
sequence (test_celestial_veil.cpp), plus static checks of the call site order
(after water, before UI, gated like the discs), the raw-depth classification,
and the slot budgets. No device or game."""

import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import hashlib,json,os,re,subprocess,tempfile
HERE=Path(__file__).resolve().parent

with tempfile.TemporaryDirectory(prefix='northlight-celestial-veil-') as tmp:
    binary=str(Path(tmp)/('test.exe' if os.name=='nt' else 'test'))
    command=([str(fp.zig()),'c++','-target','x86-windows-gnu','-std=c++17','-O2','-UNDEBUG'] if os.name=='nt' else
             ['c++','-std=c++17','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer'])
    subprocess.run([*command,*fp.test_include_flags(),str(HERE/'test_celestial_veil.cpp'),'-o',binary],env=fp.zig_env(),check=True)
    native=subprocess.check_output([binary],text=True).strip()
assert native.startswith('PASS'),native

def body(source,start):
    i=source.index(start);return source[i:source.index('\n}\n',i)+3]
effects=fp.src('device_frame_effects.inl').read_text()
order=['if (applied || !enabled || failed || !projectionValid) return;',
       'const bool celestial=celestialDiscs&&celestialEnabled()&&debugMode==0&&worldDebug==0;',
       'if(renderCelestialSky&&!hdr.active)renderCelestial(saved.targets[0]);',
       'gpuProfile->mark("CelestialDiscs");',
       'auto copyScene=[&]{',
       'if(!deferScene&&!copyScene())return;',
       'if(renderCelestialSky){renderCelestial(hdrFrame.surface());gpuProfile->mark("HDRCelestial");}',
       'const bool rendered=world->render(outputTarget,',
       'if(!linearHdr)celestialDiscs->renderVeil(outputTarget,NorthlightCelestialGlow::hazeAtSun(haze.haze[3],haze.shape[2],sunElevation),world->skyTransmittance());',
       'gpuProfile->mark("CelestialVeil");',
       'applied = true;']
at=[effects.index(s) for s in order]
assert at==sorted(at),list(zip(order,at))
# Tideglass also copies the target before the discs. Check the actual world
# scene copy, including its source and destination, inside the shared helper.
copy_scene=effects.split('auto copyScene=[&]{',1)[1].split('\n        };',1)[0]
assert 'ext->StretchRect(saved.targets[0],nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE)' in re.sub(r'\s+','',copy_scene)
veil_site=effects[effects.index('        if(renderDiscs){\n            const auto& haze'):effects.index('applied = true;')]
assert 'if(renderDiscs){' in veil_site and 'SetRenderTarget' not in veil_site
assert 'IDirect3DSurface9* outputTarget=linearHdr?hdrPresentBack:saved.targets[0];' in effects

native_patch=(fp.REPO/'scripts/integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
vulkan='\n'.join(line[1:] for line in native_patch.splitlines() if line.startswith('+'))
native_glare=body(vulkan,'unsigned NorthlightVulkan::DrawCelestialGlares(')
assert re.search(r'if \(!hdr\) \{[^{}]*Program\(\*device, ApplyCelestialVeil\);',native_glare)
assert native_glare.index('CopyColorRegion(state.scene, pass.x, pass.y, pass.width, pass.height)') < native_glare.index('device->Draw(pass)')
vulkan_shader=(fp.REPO/'scripts/integrations/wowdecomp/build_vulkan_effects.py').read_text(encoding='utf-8')
discard='if (!any(greaterThan(light, vec3(0.0)))) discard;'
assert vulkan_shader.index(discard) < vulkan_shader.index('texelFetch(celestialScene')

host=fp.src('celestial_disc_renderer.h').read_text()
veil=host[host.index('    bool renderVeil('):]
veil=veil[:veil.index('\n    }\n')]
assert 'SetRenderTarget' not in veil and 'SavedState' not in veil  # the caller restores; no pass switch
assert 'return NorthlightCelestialVeil::draw(d,target,veilPS,textures,c,g.bounds,g.width,g.height,veilStats);' in veil
assert 'if(!(veil>0)||!(c[12][2]+c[47][3]>0)){++veilStats.skipped;return false;}' in veil
assert veil.index('if(!(veil>0)')<veil.index('CreatePixelShader')  # no shader or call when off
shader_path=fp.src('celestial_disc_effects.hlsl');shader=shader_path.read_text()
veil_ps=body(shader,'float4 CelestialVeilPS(')
# Raw-depth classification: WDL/beyond-far silhouettes (normalised depth 1, raw
# depth below the sky sprite) are geometry; the complement of the glare.
assert 'float sky=(rawDepth>=1.0-1.0/16777216.0&&rawDepth>=DiscRepair.x-DiscRepair.z)?1:0;' in veil_ps
assert 'float geometry=(1-sky*terrainVisibility(ray))*(1-sea);' in veil_ps  # visible water takes no veil
assert 'float alpha=geometry*glareProfile(radius);' in veil_ps
assert 'overEdge' not in veil_ps  # no far-edge cut: it drew a line across near hills
compile_script=fp.tracked('compile_celestial_disc_shaders.py').read_text()
assert "'CelestialVeilPS'" in compile_script
manifest=json.loads(fp.src('celestial-disc-shader-build.json').read_text())
compiled=manifest['source_sha256']==hashlib.sha256(shader_path.read_bytes()).hexdigest()
budget={}
if compiled:
    shaders=manifest['shaders']
    assert 'CelestialHaloVisibilityPS' not in shaders
    solar=shaders['SolarVisibilityPS']
    assert solar['samplers']==[0,2,4] and solar['static_instruction_slots']<=80
    assert solar['instructions']['texldl']==3 and solar['instructions']['rep']==1
    assert 'i<SolarSamples' in body(shader,'float4 SolarVisibilityPS(')
    for entry in ('CelestialDiscPS','CelestialVeilPS'):
        assert 3 in shaders[entry]['samplers'] and 5 not in shaders[entry]['samplers'],entry
        assert shaders[entry]['static_instruction_slots']<=480 and shaders[entry]['temporary_registers']<=32,entry
        budget[entry]=shaders[entry]['static_instruction_slots']
print(json.dumps({'status':'PASS','native':native,'call_order':len(order),
                  'manifest':'compiled' if compiled else 'pending shader compile (build refuses until then)','slots':budget,
                  'game_or_gpu_launched':False},indent=2))
