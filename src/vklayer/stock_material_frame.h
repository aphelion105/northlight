#pragma once
#include "../core/material_highlight_parameters.h"
#include "../core/material_relief_parameters.h"
#include <cstdint>
#include <cmath>

namespace nlvk::stock_material {
// Mirrors StockMaterialFrame in stock_material_donor.glsl. Weather can be
// published later by the submit hook without changing the material data.
struct alignas(16) Frame {
    float weather[4]{};
    struct Relief {
        float viewport[4],projection[4],bump[4],occlusion[4],light[4],height[4],shadow[4],geometry[4];
    } materials[4]{};
    float axes[3][4]{},worldEye[4]{},light[4]{},radiance[4]{},finish[4]{};
    float lamp[4]{},lampColor[4]{},leafLight[4]{},leafColor[4]{};
    uint32_t canopy[2048]{};

    void materialRows(const NorthlightQuality::Settings& q,const float* inverseView,const float* eye,
                      float px,float py,unsigned width,unsigned height,const float* direction,float direct){
        const NorthlightMaterialRelief::Parameters params(q);
        if(!q.effects||!width||!height||!(std::abs(px)>1e-6f&&std::abs(py)>1e-6f))return;
        for(unsigned j=0;j<3;++j)std::copy_n(inverseView+4*j,3,axes[j]);
        std::copy_n(eye,3,worldEye);
        worldEye[3]=float(height);
        for(unsigned i=0;i<4;++i){
            const auto mode=q.autoBump?params.modes[i]:0u;
            if(!mode&&!(i==3&&NorthlightQuality::treeLighting(q)))continue;
            auto& m=materials[i];
            m.viewport[2]=1.f/width;m.viewport[3]=1.f/height;
            m.projection[0]=1.f/px;m.projection[1]=1.f/py;
            m.bump[0]=params.strength;m.bump[1]=params.distance;
            m.bump[2]=mode>=2?params.depth:0.f;m.bump[3]=params.reach;
            m.occlusion[0]=params.cavity;m.occlusion[1]=mode>=2?params.shadow:0.f;
            m.occlusion[2]=params.occlusionDistance;m.occlusion[3]=params.steps;
            viewDirection(direction,m.light);
            m.light[3]=std::clamp(direct,0.f,1.f);
            m.height[0]=float(q.autoHeightPolarity);m.height[1]=q.autoHeightDetails*.01f;
            m.height[2]=NorthlightMaterialRelief::heightOffset(q.autoHeightBalance);m.height[3]=float(q.autoNormalFilter);
            m.shadow[0]=params.shadowSteps;m.shadow[1]=mode?15.f:0.f;
            if(mode==3){
                const auto shape=NorthlightMaterialRelief::displacement(q,i==3);
                m.geometry[0]=shape.strength;m.geometry[1]=shape.distance;m.geometry[2]=float(shape.detail);
            }
        }
    }

    void viewDirection(const float* world,float* out)const{
        for(unsigned i=0;i<3;++i)out[i]=world[0]*axes[i][0]+world[1]*axes[i][1]+world[2]*axes[i][2];
    }

    template<class Sky>
    void highlights(const NorthlightQuality::Settings& q,const Sky& sky,float rain,float visibility){
        if(!q.effects||!sky.valid)return;
        const auto& profile=sky.profile;
        const auto& orbit=sky.orbitLight;
        if(q.autoBump&&q.autoBumpStrength&&NorthlightQuality::foreverCelestial(q)){
            const NorthlightMaterialHighlights::Surface gain(profile,orbit.sunWeight,rain);
            const bool moon=gain.sun<=0&&gain.moon>0;
            std::copy_n(moon?orbit.moon.direction:orbit.sun.direction,3,light);
            std::copy_n(moon?orbit.moonColor:orbit.sunColor,3,radiance);
            light[3]=(moon?-gain.moon:gain.sun)*visibility;
            radiance[3]=moon?128.f:float(q.autoBumpDistance);
            finish[0]=rain;finish[1]=profile.sunTerrainIce;finish[2]=profile.sunTerrainSnow;
            finish[3]=profile.localSurfaceSpecular;
        }
        if(!NorthlightQuality::treeLighting(q))return;
        const bool night=orbit.moonWeight>orbit.sunWeight;
        const auto* direction=night?orbit.moon.direction:orbit.sun.direction;
        const auto* color=night?orbit.moonColor:orbit.sunColor;
        const float amount=profile.foliageTransmission[night]*(night?orbit.moonWeight:orbit.sunWeight);
        viewDirection(direction,leafLight);
        const NorthlightMaterialHighlights::Foliage leaf(q.treeCanopy,q.treeCrown,night,amount,direction[2],leafLight[2]);
        for(unsigned i=0;i<3;++i)leafColor[i]=color[i]*visibility;
        leafLight[3]=leaf.transmission;leafColor[3]=leaf.reflection;
        materials[3].shadow[2]=leaf.crown;
    }
};
static_assert(sizeof(Frame)==16*(1+4*8+11+512));
}
