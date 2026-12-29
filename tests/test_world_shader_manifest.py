#!/usr/bin/env python3
# northlight-test:
"""Every shipped world shader agrees with its bytecode, header, assembly and device budget."""
from pathlib import Path
import hashlib,json,re,struct,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts.shaders.shader_sources import source_hashes, world_source_bytes
fp.use_source_modules()
from compile_world_shaders import ENTRIES, NORMAL_ENTRIES, normal_sources
from shader_compiler import bytecode,validate_assembly,DLL_SHA256,COMPATIBLE_DLL_SHA256

manifest=json.loads((fp.SHADERS/'world-shader-build.json').read_text())
assert manifest['normal_sources']==normal_sources()
assert all(manifest['shaders'][entry]['source_sha256']==manifest['normal_sources']['world_normals.hlsl'] for entry in NORMAL_ENTRIES)
header=fp.src('world_compiled_shaders.h').read_text()
compiled_arrays={m.group(1):[int(value,16) for value in re.findall(r'0x[0-9a-fA-F]+',m.group(2))]
                 for m in re.finditer(r'\bstatic\s+const\s+DWORD\s+k(\w+)Shader\[\]\s*=\s*\{([^}]+)\}',header)}
assert manifest['source_sha256']==hashlib.sha256(world_source_bytes(fp.SHADERS/'world_effects.hlsl')).hexdigest()
assert manifest['sources']==source_hashes(fp.SHADERS/'world_effects.hlsl')
assert manifest['shaders']['WorldCompositeHdr']['source_sha256']==manifest['source_sha256']
assert 'world_effects_composite.hlsl' in manifest['sources']
assert manifest['bump_include_sha256']==hashlib.sha256((fp.SHADERS/'auto_bump_normal.hlsl').read_bytes()).hexdigest()
assert set(manifest['shaders'])=={entry for entry,_ in ENTRIES}
extended={'ForeverFogActor','ForeverFogActorNoNoise','WorldLightingMoonCloud','WorldFog','FogClouds',
          'TemporalLightMerged','TemporalLightMergedZeroWeight'}
tiled={'WorldFogActor','FogCloudsActor','WorldFogActorTiled','FogCloudsActorTiled','WorldMaterialCompositeHdr','WorldRidgeMaterialCompositeHdr'}
tiled.update(entry for entry,_ in ENTRIES if entry.startswith(('WorldWater','MoonFloorFog','ForeverFogActorTiled')))
tiled.update({'TemporalLightMergedNative','WorldGIDetail','WorldDryMaterialCompositeHdr','WorldDryRidgeMaterialCompositeHdr'})

def verify(entry,target,info,data,words):
    assert info['target']==target and info['bytes']==len(data)
    assert info['sha256']==hashlib.sha256(data).hexdigest(),entry
    assert info.get('compiler_sha256',manifest['compiler_sha256']) in (DLL_SHA256,COMPATIBLE_DLL_SHA256)
    assert re.fullmatch('[0-9a-f]{64}',info.get('source_sha256',manifest['source_sha256']))
    shipped=compiled_arrays[entry]
    assert shipped==list(words),entry
    assert struct.pack('<'+'I'*len(words),*words)==data
    stats=validate_assembly(fp.COMPILED/(entry+'.bin.asm'),target,
                            slot_limit=1024 if entry in {'UnifiedDirectionalShadow','WorldWaterMaterialCompositeHdr'} else 768 if entry in tiled else 600 if entry in extended else 512)
    assert all(info[key]==value for key,value in stats.items()),entry
    if entry in extended|tiled or entry=='UnifiedDirectionalShadow':
        assert f'k{entry}ShaderSlots = {stats["static_instruction_slots"]};' in header

for entry,target in ENTRIES:
    data,words=bytecode(fp.COMPILED/(entry+'.bin'),target)
    info=manifest['shaders'][entry]
    verify(entry,target,info,data,words)
    for wrong_data,wrong_info in ((data[:-4]+bytes(4),info),(data,{**info,'static_instruction_slots':0})):
        try:verify(entry,target,wrong_info,wrong_data,words)
        except AssertionError:pass
        else:raise AssertionError('corrupt bytecode/metadata was accepted: '+entry)
world=fp.src('world_renderer.h').read_text()
# Dry HDR reuses the four lighting distances for material selection.
# Only the fallback for narrow sky holes may read eight additional distances.
def loads(body):
    return sorted(map(int,re.findall(r'\btexldl?\b[^\n]*, s(\d+)\b',body)))
for dry,depth_reads in [('WorldDryMaterialCompositeHdr',1),('WorldDryRidgeMaterialCompositeHdr',5)]:
    assert manifest['shaders'][dry]['source_sha256']==manifest['source_sha256']
    assembly=(fp.COMPILED/(dry+'.bin.asm')).read_text()
    counts=dict(re.findall(r'\bdefi\s+(i\d+),\s*(\d+),',assembly))
    loops=re.findall(r'\brep\s+(i\d+)\b(.*?)\bendrep\b',assembly,re.S)
    assert [int(counts[reg]) for reg,_ in loops]==[4,8]
    assert loads(loops[0][1])==[0,3,4,8,10,12,15] and loads(loops[1][1])==[15]
    relit=re.search(r'\bif_\w+\b(.*?)\bendif\b',loops[0][1],re.S)
    assert relit and loads(relit.group(1))==[0,3,8,10,12]
    assert loads(assembly).count(15)==2 and loads(assembly).count(11)==1
    assert loads(assembly).count(1)==depth_reads  # Raw depth plus four slope samples on ridges.
composite=fp.src('world_composite.h').read_text()
assert 'variant?kWorldDryRidgeMaterialCompositeHdrShaderSlots:kWorldDryMaterialCompositeHdrShaderSlots' in composite
assert 'caps.MaxPixelShader30InstructionSlots>=slots' in composite
assert 'drop(dryMaterialPS_[i]);dryMaterialTried_[i]=false;' in composite
assert 'if(!dryMaterial)d->SetPixelShader(mainShader);' in composite
for name in ['world_screen_resources.inl','world_geometry_resources.inl','world_directional_visibility.h']:
    world=world.replace('#include "'+name+'"',fp.src(name).read_text())
regional=fp.src('world_regional_fog_gpu.h').read_text()
assert 'caps.MaxPixelShader30InstructionSlots>=std::max(kWorldFogActorShaderSlots,kFogCloudsActorShaderSlots)' in regional
assert 'regionalFogGpu.createOptional(d);' in world
assert 'caps.MaxPixelShader30InstructionSlots>=kUnifiedDirectionalShadowShaderSlots' in world
# This imported-atmosphere variant uses the existing optional extended budget;
# it must remain capability-gated rather than raising the baseline SM3 limit.
imported=fp.src('world_forever_fog_shaders.h').read_text()
if 'ForeverFogActor' in manifest['shaders']:
    assert 'caps.MaxPixelShader30InstructionSlots>=kForeverFogActorShaderSlots' in imported
    assert 'd->CreatePixelShader(kForeverFogActorShader,&actor_)' in imported
fog=fp.src('world_atmospheric_fog.inl').read_text()
assert 'foreverFog.reset();' in world
for entry in ('ForeverFogActorTiled','ForeverFogActorTiledNoNoise'):
    assert 'caps.MaxPixelShader30InstructionSlots>=k'+entry+'ShaderSlots' in imported
    assert 'd->CreatePixelShader(k'+entry+'Shader,' in imported
assert 'foreverFog.select(fogActorCurrent,fogActorTiledCurrent,fading,noise)' in fog
actor=fp.src('world_actor_shadows.h').read_text()
assert 'caps.MaxPixelShader30InstructionSlots>=std::max(kWorldFogActorTiledShaderSlots,kFogCloudsActorTiledShaderSlots)' in actor
assert world.count('d->GetDeviceCaps(&caps);prepareActorShaders(caps);')==2
moon=fp.src('world_moon_floor_fog.h').read_text()
assert 'caps.MaxPixelShader30InstructionSlots<slots[index]||caps.PS20Caps.NumTemps<temps[index]' in moon
assert all(f'k{entry}ShaderSlots' in moon for entry,_ in ENTRIES if entry.startswith('MoonFloorFog'))
print(f'PASS {len(ENTRIES)} shader binaries/header arrays, assembly metrics, capabilities; corrupt data/slot controls rejected')
