#pragma once
#include "regional_fog_cache.h"
#include "local_light_selection.h"
#include "../sky/fog_clouds.h"
#include <future>

namespace nl11 {
struct Environment {
    using V=NorthlightGI::Vec3;
    struct Noise {
        std::vector<uint8_t> voxels=NorthlightFogClouds::generate();
        NorthlightFogClouds::Quantiles distribution=NorthlightFogClouds::quantiles(voxels.data());
    };
    struct Region {
        std::string map;
        V eye;
        NorthlightRegionalFog::Region areas;
        std::unique_ptr<NorthlightRegionalFog::Field> fog;
        std::vector<std::array<float,4>> floor;
        float floorMin=1e20f;
        unsigned floorCells=0;
        std::vector<NorthlightLocalLights::Light> lamps,flames;
        const Noise *noise=nullptr;
    };
    std::string root;
    NorthlightLocalLights::Cache lights;
    unsigned limit;
    bool fogEnabled,authoredFog=false,heatEnabled=false;
    unsigned bankDensity=0;
    NorthlightFogClouds::Wind wind;
    ULONGLONG lastWind=0;
    float dense=0,lush=1;
    Region resident;
    ComPtr<ID3D11ShaderResourceView> fogMap,floorMap;
    ComPtr<ID3D11ShaderResourceView> noiseMap;
    std::future<Region> pending;
    std::string submittedMap;
    V submittedEye;
    Environment(std::string path,unsigned lamps,bool fog):root(path),lights(path+"/lights"),limit(lamps),fogEnabled(fog) {}
    Region load(std::string map,V eye) {
        using namespace NorthlightRegionalFog;
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Region result;
        result.map=map; result.eye=eye;
        result.areas=loadRegion(root+"/fog",map,eye.x,eye.y);
        if (fogEnabled && !result.areas.tiles.empty()) {
            std::string error;
            auto field=std::make_unique<Field>();
            if (buildCachedField(root,map,eye,result.areas,*field,error) && (field->fogCells || field->airCells))
                result.fog=std::move(field);
            if (result.fog && result.fog->citySurfaceCells) {
                result.floor.resize(N*N);
                for (unsigned y=0;y<N;++y) for (unsigned x=0;x<N;++x) {
                    auto &corners=result.floor[y*N+x];
                    corners=directFloorCorners(*result.fog,x,y);
                    const float minimum=*std::min_element(corners.begin(),corners.end());
                    result.floorMin=std::min(result.floorMin,minimum);
                    result.floorCells+=minimum<1e19f;
                }
            }
        }
        float position[]={eye.x,eye.y,eye.z};
        if ((limit || heatEnabled) && lights.loadLights(map,position,(limit?NorthlightLocalLightSelection::VisibilityEnd:8.f)+RefreshDistance,result.lamps)) {
            if (heatEnabled) for (const auto& lamp:result.lamps)
                if (lamp.flags&NorthlightLocalLights::FirePulse) result.flames.push_back(lamp);
            if (!limit) result.lamps.clear();
            result.lamps.erase(std::remove_if(result.lamps.begin(),result.lamps.end(),[](auto &light) {
                return (light.flags&NorthlightLocalLights::RequiresNative)!=0;
            }),result.lamps.end());
        }
        if (result.fog && (bankDensity || authoredFog)) {
            static const Noise baked;
            result.noise=&baked;
        }
        return result;
    }
    void update(ID3D11Device *d,const std::string &map,const float *camera) {
        using namespace NorthlightRegionalFog;
        V eye(camera[0],camera[1],camera[2]);
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto result=pending.get();
                if (result.map==map) {
                    const auto upload=[&](const void *bytes) {
                        ComPtr<ID3D11ShaderResourceView> view;
                        if (!bytes) return view;
                        D3D11_TEXTURE2D_DESC desc{};
                        desc.Width=desc.Height=N; desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
                        desc.Usage=D3D11_USAGE_IMMUTABLE; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
                        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                        D3D11_SUBRESOURCE_DATA data{bytes,N*sizeof(Texel),0};
                        ComPtr<ID3D11Texture2D> texture;
                        if (SUCCEEDED(d->CreateTexture2D(&desc,&data,&texture))) d->CreateShaderResourceView(texture.Get(),nullptr,&view);
                        return view;
                    };
                    fogMap=upload(result.fog?result.fog->texels.data():nullptr);
                    floorMap=upload(result.floorCells?result.floor.data():nullptr);
                    result.floor={};resident=std::move(result);
                    if (resident.noise && !noiseMap) {
                        constexpr UINT n=NorthlightFogClouds::N;
                        D3D11_TEXTURE3D_DESC desc{n,n,n,1,DXGI_FORMAT_R8_UNORM,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
                        D3D11_SUBRESOURCE_DATA data{resident.noise->voxels.data(),n,n*n};
                        ComPtr<ID3D11Texture3D> texture;
                        if (SUCCEEDED(d->CreateTexture3D(&desc,&data,&texture))) d->CreateShaderResourceView(texture.Get(),nullptr,&noiseMap);
                    }
                }
            } catch (const std::exception &) { submittedMap.clear(); }
        }
        auto travel=eye-submittedEye;
        if (!pending.valid() && (map!=submittedMap || dot(travel,travel)>=RefreshDistance*RefreshDistance)) {
            try { pending=std::async(std::launch::async,&Environment::load,this,map,eye); submittedMap=map; submittedEye=eye; }
            catch (const std::system_error &) {}
        }
    }
    NorthlightFogClouds::Frame prepareBanks(const float *eye,float wet,float (*c)[4]) {
        if (!bankDensity || !resident.fog || !resident.noise || !noiseMap) return {};
        const auto now=GetTickCount64();
        const float dt=lastWind?float(now-lastWind)*.001f:0;
        lastWind=now;
        using namespace NorthlightRegionalFog;
        const auto &f=*resident.fog;
        float x=(eye[0]-f.originX)/Spacing,y=(eye[1]-f.originY)/Spacing;
        float denseTarget=0,lushTarget=lush;
        if (x>=0 && y>=0 && x<N-1 && y<N-1) {
            const auto k=unsigned(y)*N+unsigned(x);
            if (f.texels[k].height>0) {
                denseTarget=std::clamp((f.texels[k].height-2.5f)/2.5f,0.f,1.f);
                lushTarget=f.lush[k]?1.f:0.f;
            }
        }
        NorthlightFogClouds::smoothDensePair(dense,denseTarget,lush,lushTarget,dt);
        wind.advance(dt,wet);
        const auto density=unsigned(std::lround(bankDensity*NorthlightFogClouds::denseZoneDamp(dense)));
        const auto frame=NorthlightFogClouds::derive(1,density,wet,c[31][3],wind,eye,&resident.noise->distribution,lush);
        if (frame.active) NorthlightFogClouds::shaderConstants(frame,&c[59]);
        return frame;
    }
};
}
