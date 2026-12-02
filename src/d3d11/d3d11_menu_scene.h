#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include "effect_registers.h"
#include "equipment_lights.h"
#include "world_gi.h"
#include "../world/sky_lighting_decode.h"
#include "d3d11_menu_weather_catalog.h"

namespace nl11 {
struct MenuFrame {
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> color;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depth;
    NorthlightEffectRegisters::Screen camera;
    NorthlightWmoContext::Lighting light;
    NorthlightMenu::Mood mood=NorthlightMenu::Mood::Unknown;
    std::string key;
    std::vector<NorthlightGI::PointLight> points;
    float world[256][4]{};
    bool lit=false,geometryStarted=false,skySeeded=false;
    unsigned casterDraws=0;

    bool lighting(const float (&native)[31][4]) {
        const auto &direct=native[10],&ambient=native[11],&direction=native[12];
        if (!(std::abs(direct[3]-ambient[0])<.001f && std::abs(ambient[3]-direction[0])<.001f)) return false;
        const float length=std::hypot(direction[0],direction[1],direction[2]);
        if (!(length>.98f && length<1.02f)) return false;
        for (unsigned i=0;i<3;++i)
            if (!(direct[i]>=0 && direct[i]<=1 && ambient[i]>=0 && ambient[i]<=4)) return false;
        const float localDirection[]={-direction[0]/length,direction[2]/length,-direction[1]/length};
        for (unsigned i=0;i<3;++i) {
            light.lightDirection[i]=world[16][i]=localDirection[i];
            light.direct[i]=world[17][i]=direct[i];
            light.ambient[i]=world[18][i]=ambient[i];
        }
        lit=true;
        return true;
    }
    void projection() {
        // Stock Model2 supplies view-space vertices. Use a right-handed local basis with Z up.
        constexpr float view[16]={1,0,0,0,0,0,1,0,0,-1,0,0,0,0,0,1};
        NorthlightEffectRegisters::cameraRows(camera,view,world);
    }
    void observePoints(const float *bank,unsigned count) {
        using namespace NorthlightGI;
        using namespace NorthlightEquipmentLights;
        Native values[4]; bool valid[4];
        decodeBank(bank,count,world[3],world[6],values,valid);
        for (unsigned i=0;i<count && i<4 && points.size()<NorthlightEquipmentLights::Capacity;++i) {
            if (!valid[i]) continue;
            const auto fitted=NorthlightEquipmentLights::light(values[i],i,1);
            PointLight point{{fitted.position[0],fitted.position[1],fitted.position[2]},
                Vec3(fitted.diffuse[0],fitted.diffuse[1],fitted.diffuse[2])*3.14159265f,
                fitted.attenuationStart,fitted.attenuationEnd};
            const bool duplicate=std::any_of(points.begin(),points.end(),[&](const PointLight &old) {
                const auto offset=point.position-old.position,change=point.irradiance-old.irradiance;
                return dot(offset,offset)<.0025f && dot(change,change)<.0025f &&
                    std::abs(point.attenuationEnd-old.attenuationEnd)<.05f;
            });
            if (!duplicate) points.push_back(point);
        }
    }
};
}
