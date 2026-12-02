#pragma once
#include "d3d11_water_program.h"
#include "TideglassUnderFoam.h"
#include "TideglassUnderShared.h"
#include "TideglassUnderScenery.h"
#include "TideglassSlimeUnderScenery.h"
#include "UnderwaterMirror.h"
#include "TideglassObservedAir.h"
#include "../sky/weather_state.h"

namespace nl11 {
struct UnderwaterAir {
    WaterProgram shader;
    Texture observation;
    ULONGLONG capturedAt=0;
    float position[3]{},direction[3]{},intensity=0;
    NorthlightWeather::Kind weather=NorthlightWeather::Kind::None;

    void remember(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11Buffer *constants,float (&c)[256][4],
                  ID3D11ShaderResourceView **src,ID3D11ShaderResourceView *finished,float farZ,
                  const NorthlightWeather::State &current,ULONGLONG now) {
        const float rightZ=c[4][2]/c[2][0],upZ=c[5][2]/c[2][1];
        const float top=c[6][2]-rightZ*c[2][2]-upZ*c[2][3]+std::abs(rightZ)+std::abs(upZ);
        if (top<=0 || (capturedAt && now-capturedAt<200)) return;
        const auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
        if ((!shader.shader && !shader.init(dev,bytes_TideglassObservedAir)) ||
            (!observation.rtv && !observation.create(dev,2,8,fmt,fmt,{1,0},true))) return;
        const D3D11_VIEWPORT vp{0,0,2,8,0,1};ctx->RSSetViewports(1,&vp);
        // The second output contains direct observations; the first also carries prior sky history.
        ID3D11RenderTargetView *targets[]={nullptr,observation.rtv.Get()};
        ctx->OMSetRenderTargets(2,targets,nullptr);
        float grid[4];std::copy_n(c[46],4,grid);
        c[46][0]=src[4]?1.f:0.f;c[46][1]=1.f/std::max(farZ,1.f);
        ctx->UpdateSubresource(constants,0,nullptr,c,0,0);
        auto *before=src[2];src[2]=finished;
        shader.bind(ctx,src);ctx->Draw(3,0);
        src[2]=before;std::copy_n(grid,4,c[46]);
        ctx->UpdateSubresource(constants,0,nullptr,c,0,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        capturedAt=now;weather=current.kind;intensity=current.intensity;
        std::copy_n(c[7],3,position);std::copy_n(c[11],3,direction);
    }
    float weight(const float *eye,const float *light,const NorthlightWeather::State &current,ULONGLONG now) const {
        if (!capturedAt || current.kind!=weather) return 0;
        float moved2=0,turned2=0;
        for (unsigned i=0;i<3;++i) {
            const float moved=eye[i]-position[i],turned=light[i]-direction[i];
            moved2+=moved*moved;turned2+=turned*turned;
        }
        const float age=(now-capturedAt)*.001f;
        return std::clamp(std::min({(120.f-age)/60.f,(96.f-std::sqrt(moved2))/48.f,
            (.15f-std::sqrt(turned2))/.10f,(.3f-std::abs(current.intensity-intensity))/.2f}),0.f,1.f);
    }
};

struct UnderwaterSurface {
    WaterProgram foam,shared,waterMirror,slimeMirror,reflection;
    Texture colour,depth;
    UINT width=0,height=0;
    ComPtr<ID3D11Query> query;
    bool waiting=false;

    void init(ID3D11Device *d) {
        foam.init(d,bytes_TideglassUnderFoam);shared.init(d,bytes_TideglassUnderShared);
        waterMirror.init(d,bytes_TideglassUnderScenery);slimeMirror.init(d,bytes_TideglassSlimeUnderScenery);
        reflection.init(d,bytes_UnderwaterMirror);
        D3D11_QUERY_DESC q{D3D11_QUERY_OCCLUSION,0};d->CreateQuery(&q,&query);
    }
    bool prepare(ID3D11Device *d,UINT w,UINT h,unsigned percent) {
        if (!reflection.shader) return false;
        w=std::max(1u,(w*percent+99)/100);h=std::max(1u,(h*percent+99)/100);
        if (width==w && height==h) return true;
        Texture rgb,z;
        const auto rgba=DXGI_FORMAT_R16G16B16A16_FLOAT,r=DXGI_FORMAT_R32_FLOAT;
        if (!rgb.create(d,w,h,rgba,rgba,{1,0},true) || !z.create(d,w,h,r,r,{1,0},true)) return false;
        colour=std::move(rgb);depth=std::move(z);width=w;height=h;return true;
    }
    void drawMirror(ID3D11DeviceContext *ctx,ID3D11ShaderResourceView **src,UINT64 &hits) {
        ID3D11RenderTargetView *targets[]={colour.rtv.Get(),depth.rtv.Get()};
        const float clear[4]{};
        for (auto *target:targets) ctx->ClearRenderTargetView(target,clear);
        ctx->OMSetRenderTargets(2,targets,nullptr);
        const D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};ctx->RSSetViewports(1,&vp);
        reflection.bind(ctx,src);
        if (waiting && ctx->GetData(query.Get(),&hits,sizeof hits,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK) waiting=false;
        const bool measure=query && !hits && !waiting;
        if (measure) ctx->Begin(query.Get());
        ctx->Draw(3,0);
        if (measure) {ctx->End(query.Get());waiting=true;}
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        src[12]=colour.srv.Get();src[13]=depth.srv.Get();
    }
};
}
