#pragma once
#include "SkyDome.h"
#include "d3d11_family_profile.h"
#include "expansion_atmosphere.h"

namespace nl11 {
struct Sky {
    NorthlightForever::Table atmosphere;
    NorthlightForever::Transition transition;
    NorthlightForever::Frame lighting;
    ComPtr<ID3D11PixelShader> dome;
    std::string map;
    float projection[3]{};
    bool reported=false;

    bool init(ID3D11Device *d,const std::filesystem::path &root) {
        atmosphere.load(NorthlightFiles::pathUtf8(root/"forever-atmosphere.bin"));
        return SUCCEEDED(d->CreatePixelShader(bytes_SkyDome,sizeof bytes_SkyDome,nullptr,&dome));
    }

    void update(const NorthlightX64World::Scene &scene,const NorthlightWmoContext::Lighting &native,
                const float *proj,const NorthlightRegionalFog::Region *region,float storm,const float *nativeFog) {
        auto palette=atmosphere.sample(scene.map,scene.pose,native.dayFraction,storm);
        if (!palette.valid && region)
            palette=NorthlightExpansionAtmosphere::sample(*region,scene.map,scene.pose,native.dayFraction,storm,native.direct,native.ambient,nativeFog);
        lighting=transition.update(palette,scene.map,scene.pose,GetTickCount64()*.001);
        map=scene.map;
        std::copy_n(proj,3,projection);
    }

    bool draw(ID3D11DeviceContext1 *ctx,ID3D11Buffer *constants,const DrawCall &call,UINT width,UINT height,
              FamilyProfile *costs) {
        // DNSky::GenSphere builds six strips of 25 index pairs. The planet billboards
        // and the 374-index foreground cloud dome use other draws in the same viewport.
        if (!lighting.skyValid || !call.indexed || call.count!=300 || call.instances!=1) return false;
        D3D11_PRIMITIVE_TOPOLOGY topology; ctx->IAGetPrimitiveTopology(&topology);
        D3D11_VIEWPORT vp{}; UINT count=1; ctx->RSGetViewports(&count,&vp);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP || count!=1 || vp.Width!=width || vp.Height!=height ||
            vp.MinDepth<.999f || vp.MaxDepth!=1 || vp.TopLeftX || vp.TopLeftY) return false;
        NorthlightX64World::Scene scene{};
        NorthlightWorldCamera::Camera camera{};
        using namespace NorthlightX64World;
        if (!readSceneWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(read),worldImage(),scene) ||
            !std::memchr(scene.map,0,sizeof scene.map) || scene.transformed || map!=scene.map ||
            !NorthlightWorldCamera::decodeBasis(scene.pose,projection[2],camera,nullptr)) return false;
        FamilyPass timing(costs,CostFamily::Sky,"Sky dome palette");
        float c[256][4]{};
        c[0][0]=1.f/width; c[0][1]=1.f/height;
        std::copy_n(projection,3,c[1]); std::memcpy(c[2],camera.inverseView,64);
        for (int i=0;i<6;++i) std::copy_n(lighting.sky.color[i],3,c[51+i]);
        ComPtr<ID3D11PixelShader> ps; ctx->PSGetShader(&ps,nullptr,nullptr);
        ComPtr<ID3D11Buffer> old; UINT first=0,length=0; ctx->PSGetConstantBuffers1(0,1,&old,&first,&length);
        ctx->UpdateSubresource(constants,0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,&constants);
        ctx->PSSetShader(dome.Get(),nullptr,0); call.submit(ctx);
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->PSSetConstantBuffers1(0,1,old.GetAddressOf(),&first,&length);
        return true;
    }
};
}
