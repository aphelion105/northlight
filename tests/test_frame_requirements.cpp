#include "frame_requirements.h"
#include <cassert>
#include <cstdio>

using NorthlightFrameRequirements::make;

int main() {
    NorthlightQuality::Settings q;
    q.localLights=q.contactAO=q.weather=q.celestialEffects=0;
    NorthlightEffectSwitches::Settings effects{false,false,false};
    auto off=make(q,effects,false);
    assert(!off.geometry&&!off.lighting&&!off.modelNormals&&!off.materials);
    assert(off.screenGroups()==1&&off.geometryGroups()==0);
    assert(!off.waterMask);
    q.weather=1;
    assert(!make(q,effects,false).waterMask);
    q.weather=0;q.celestialEffects=1;
    assert(make(q,effects,false).waterMask);
    q.celestialEffects=0;

    q.contactAO=1;
    auto ao=make(q,effects,false);
    assert(ao.ao&&!ao.geometry&&!ao.lighting&&!ao.modelNormals);
    assert(ao.waterMask);
    assert(ao.screenGroups()==off.screenGroups()&&ao.geometryGroups()==0);
    q.contactAO=0;

    auto potential=make(q,effects,true),actual=make(q,effects,false);
    assert(potential.materials&&potential.lighting&&potential.modelNormals&&!potential.geometry);
    assert((potential.screenGroups()&8)&&!actual.materials&&!actual.lighting);
    auto diagnostic=make(q,effects,false,true);
    assert(diagnostic.lighting&&diagnostic.modelNormals&&!diagnostic.materials&&!diagnostic.geometry);
    assert(diagnostic.waterMask&&potential.waterMask&&!actual.waterMask);

    effects.shadows=true;q.shadowProvider=1;
    auto shadow=make(q,effects,false);
    assert(shadow.shadows&&shadow.geometry&&shadow.lighting&&(shadow.geometryGroups()&1));
    q.shadowProvider=0;
    auto game=make(q,effects,false);
    assert(!game.shadows&&!game.lighting&&game.geometryGroups()==0);
    q.shadowProvider=1;
    auto unavailable=make(q,effects,false,false,false);
    assert(!unavailable.shadows&&!unavailable.lighting&&unavailable.geometryGroups()==0);
    assert(shadow.waterMask&&!game.waterMask&&!unavailable.waterMask);
    effects.shadows=false;

    using NorthlightQuality::showOriginalTerrainShadows;
    q.disableOriginalTerrainShadows=1;
    assert(showOriginalTerrainShadows(q,true,false));
    assert(!showOriginalTerrainShadows(q,true,true));
    assert(!showOriginalTerrainShadows(q,false,false));
    q.shadowProvider=0;
    assert(showOriginalTerrainShadows(q,true,true));
    q.shadowProvider=1;
    q.disableOriginalTerrainShadows=0;
    assert(showOriginalTerrainShadows(q,true,true));

    effects.gi=true;q.giStrength=1;
    auto gi=make(q,effects,false);
    assert(gi.probes&&gi.geometry&&gi.modelNormals&&gi.geometryGroups()==2);
    q.giStrength=0;
    auto zeroGI=make(q,effects,false);
    assert(!zeroGI.geometry&&!zeroGI.probes&&!zeroGI.lighting&&zeroGI.geometryGroups()==0);
    effects.gi=false;

    // Fog owns distance/history without acquiring surface lighting or model normals.
    effects.fog=true;
    auto fog=make(q,effects,false);
    assert(fog.fog&&!fog.geometry&&fog.distance&&!fog.lighting&&!fog.modelNormals);
    assert((fog.screenGroups()&518)==516&&fog.geometryGroups()==0);
    effects.fog=false;

    q.localLights=1;q.localLightLimit=0;
    assert(!make(q,effects,false).local&&!make(q,effects,false).lighting);
    q.localLightLimit=1;
    auto local=make(q,effects,false);
    assert(local.local&&local.geometry&&local.lighting&&(local.screenGroups()&64));
    q.localLights=0;
    assert(!make(q,effects,false).local);

    // AO/weather toggle combinations cannot accidentally acquire another
    // effect's geometry, light, shadow, fog or material resource groups.
    for(unsigned bits=0;bits<256;++bits) {
        effects={bool(bits&1),bool(bits&2),bool(bits&4)};
        q.giStrength=(bits&8)?100:0;q.shadowProvider=bool(bits&16);
        q.localLights=bool(bits&32);q.localLightLimit=(bits&64)?16:0;
        const bool materials=bits&128;
        q.contactAO=q.weather=0;
        auto base=make(q,effects,materials);
        assert(base.distance==(base.lighting||base.fog));
        assert(base.waterMask==(base.lighting||base.fog));
        q.contactAO=q.weather=1;
        auto layers=make(q,effects,materials);
        assert(!base.ao&&!base.weather&&layers.ao&&layers.weather);
        assert(layers.waterMask);
        assert(base.screenGroups()==layers.screenGroups());
        assert(base.geometryGroups()==layers.geometryGroups());
        assert(base.geometry==layers.geometry&&base.lighting==layers.lighting);
        assert(base.modelNormals==layers.modelNormals&&base.materials==layers.materials);
    }
    std::puts("FRAME_REQUIREMENTS_PASS isolated consumers, provider readiness, potential/actual material demand, 256 independent layer combinations");
}
