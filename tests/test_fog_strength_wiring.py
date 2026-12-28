#!/usr/bin/env python3
"""Regional fog strength (profile fog_strength): every evaluator of the medium applies the same multiplier - source checks, no compiler.
Air: airDensity carries it (c22.w, c32.xy, the .0017 floor, the imported layers); ground: c29.w (FogStrength) multiplies the ground term in
the three fog shaders and in every CPU mirror (NorthlightSpellFog::March); rain's air, fog banks and horizon haze are not scaled."""

import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp

atmosphere=fp.src('world_atmosphere_frame.inl').read_text()
march=fp.src('spell_fog_march.h').read_text()
d3d11=fp.src('d3d11_addon.cpp').read_text()
d3d11_spell=fp.src('d3d11_spell_fog.h').read_text()
frameconst=fp.src('world_frame_constants.inl').read_text()
geometry=(fp.SHADERS/'world_effects_geometry.hlsl').read_text()
ground='max(field.y+field.z*RegionalFogInfo.w,0)*FogStrength*vertical*vertical;'
checks={
    'air density includes fogStrength':'NorthlightImportedFog::medium(volumePalette,c[31][3]);' in atmosphere and 'fogDensity(profile,night)*profile.fogStrength;' in fp.src('imported_fog_bank.h').read_text(),
    'rain air is not scaled':'const float airFloor=NorthlightAtmosphere::air(c[31][3],airDensity,volumeHeightScale,c[32],c[22][3],wx.airExtinction()*denseDamp);' in atmosphere,
    'c29.w written from the profile':'c[29][3]=volumePalette.fogStrength;' in atmosphere,
    'FogStrength is c29.w':'#define FogStrength LegacyDirect.w' in geometry and 'LegacyDirect : register(c29)' in geometry,
    'CPU march carries the ground multiplier':'groundStrength=1;' in march and 'm.groundStrength*vertical*vertical' in march,
    'both host marches copy c29.w':'worldMedium(c,airFloor)' in atmosphere and 'mediumFromRows(rows,rows[22][3],floor,rows[29][3])' in march,
    'D3D11 density uses the shared medium':'NorthlightImportedFog::medium(profile,night)' in d3d11 and 'density=medium.airDensity' in d3d11,
    'D3D11 scales authored fog once':d3d11.count('NorthlightImportedFog::scaleLayers(frame.authoredFog,medium,sun)')==1,
    'D3D9 scales authored fog once':atmosphere.count('NorthlightImportedFog::scaleLayers(a.imported,importedMedium,')==1,
    'Vulkan uses the same solar response':'NorthlightImportedFog::scaleLayers(scaled, fog.medium, fog.sourceWeights[0]);' in fp.src('fog_state.h').read_text(),
    'D3D11 writes world[29].w':'frame.world[29][3]=profile.fogStrength;' in d3d11,
    'D3D11 lamp march reads c29.w':'worldMedium(c,c[59][3])' in d3d11 and 'worldMedium(world,world[59][3])' in d3d11_spell,
    'D3D9 bank copies c29.w':'c[29][3]=atmosphere.c[29][3];' in frameconst,
    'D3D9 atmosphere c29.w starts neutral':'AtmosphereFrame(){c[29][3]=1;}' in atmosphere,
    'D3D11 world[29].w neutral before the profile block':'frame.world[29][3]=1;' in d3d11 and d3d11.index('frame.world[29][3]=1;')<d3d11.index('if (current && frame.camera && frame.hasSky) {',d3d11.index('frame.graded=s.appearance->prepare')),
}
for name in ('atmosphere','entries','filter'):
    checks[f'{name} ground term reads FogStrength']=ground in (fp.SHADERS/f'world_effects_fog_{name}.hlsl').read_text()
for label,ok in checks.items(): print(('PASS ' if ok else 'FAIL ')+label)
sys.exit(0 if all(checks.values()) else 1)
