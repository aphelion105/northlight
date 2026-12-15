#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include "effect_registers.h"
#include "equipment_lights.h"
#include "world_gi.h"
#include "../world/sky_lighting_decode.h"
#include "../world/menu_backdrop.h"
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
        NorthlightMenuBackdrop::Light found;
        if (!NorthlightMenuBackdrop::lighting(native,found)) return false;
        for (unsigned i=0;i<3;++i) {
            light.lightDirection[i]=world[16][i]=found.direction[i];
            light.direct[i]=world[17][i]=found.direct[i];
            light.ambient[i]=world[18][i]=found.ambient[i];
        }
        lit=true;
        return true;
    }
    void projection() {
        NorthlightEffectRegisters::cameraRows(camera,NorthlightMenuBackdrop::viewRows(),world);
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
