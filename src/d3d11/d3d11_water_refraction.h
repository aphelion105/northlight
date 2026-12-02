#pragma once
#include "d3d11_water_program.h"
#include "TideglassRefraction.h"
#include "TideglassPull.h"
#include "TideglassPush.h"

namespace nl11 {
struct WaterRefraction {
    struct Pair { Texture colour,hit; UINT w=0,h=0; };
    static constexpr int levels=8;
    Pair pull[levels],push[levels-1];
    WaterProgram seed,reduce,expand;
    bool init(ID3D11Device *d) {
        return seed.init(d,bytes_TideglassRefraction) && reduce.init(d,bytes_TideglassPull) && expand.init(d,bytes_TideglassPush);
    }
    static bool allocate(ID3D11Device *d,Pair &p,UINT w,UINT h) {
        if (p.w==w && p.h==h) return true;
        Pair next;
        const auto rgba=DXGI_FORMAT_R16G16B16A16_FLOAT,rg=DXGI_FORMAT_R16G16_FLOAT;
        if (!next.colour.create(d,w,h,rgba,rgba,{1,0},true) || !next.hit.create(d,w,h,rg,rg,{1,0},true)) return false;
        next.w=w;next.h=h;p=std::move(next);return true;
    }
    static void bind(ID3D11DeviceContext *ctx,const Pair &pair) {
        ID3D11RenderTargetView *targets[]={pair.colour.rtv.Get(),pair.hit.rtv.Get()};
        ctx->OMSetRenderTargets(2,targets,nullptr);
        const D3D11_VIEWPORT viewport{0,0,float(pair.w),float(pair.h),0,1};
        ctx->RSSetViewports(1,&viewport);
    }
    bool draw(ID3D11Device *dev,ID3D11DeviceContext *ctx,Contact &renderer,UINT w,UINT h,ID3D11ShaderResourceView **scene) {
        if (!seed.shader || !reduce.shader || !expand.shader) return false;
        w=(w+1)/2;h=(h+1)/2;
        for (int i=0;i<levels;++i) {
            if (!allocate(dev,pull[i],w,h) || (i+1<levels && !allocate(dev,push[i],w,h))) return false;
            w=(w+1)/2;h=(h+1)/2;
        }
        bind(ctx,pull[0]);seed.bind(ctx,scene);ctx->Draw(3,0);
        auto constants=[&](float x,float y,float z,float fourth) {
            const float c[256][4]={{x,y,z,fourth}};
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        };
        ID3D11SamplerState *filters[]={renderer.point.Get(),renderer.point.Get(),renderer.linear.Get(),renderer.linear.Get()};
        ctx->PSSetSamplers(0,4,filters);
        for (int i=1;i<levels;++i) {
            const auto &fine=pull[i-1];
            ID3D11ShaderResourceView *src[]={fine.colour.srv.Get(),fine.hit.srv.Get()};
            constants(1.f/fine.w,1.f/fine.h,float(fine.w),float(fine.h));
            bind(ctx,pull[i]);reduce.bind(ctx,src);ctx->Draw(3,0);
        }
        const Pair *coarse=&pull[levels-1];
        for (int i=levels-2;i>=0;--i) {
            const auto &fine=pull[i];
            ID3D11ShaderResourceView *src[]={fine.colour.srv.Get(),fine.hit.srv.Get(),coarse->colour.srv.Get(),coarse->hit.srv.Get()};
            constants(1.f/fine.w,1.f/fine.h,i==0?1.f:0.f,0);
            bind(ctx,push[i]);expand.bind(ctx,src);ctx->Draw(3,0);coarse=&push[i];
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        scene[14]=coarse->colour.srv.Get();scene[15]=coarse->hit.srv.Get();return true;
    }
};
}
