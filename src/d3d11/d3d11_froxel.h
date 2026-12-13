#pragma once
#include "atmosphere_parameters.h"
#include <dxgi1_4.h>
#include "VolumeInject.h"
#include "VolumeInjectQuiet.h"
#include "VolumeInjectActor.h"
#include "VolumeInjectActorQuiet.h"
#include "VolumeInjectAmbient.h"
#include "VolumeInjectAmbientQuiet.h"
#include "VolumeTemporal.h"
#include "VolumePrefixFirst.h"
#include "VolumePrefix.h"
#include "VolumeResolve.h"

namespace nl11 {
template<class Pass,class Texture> struct FogFroxels {
    Pass injection[3][2],temporal,firstPrefix,prefix,resolve;
    ComPtr<ID3D11BlendState> addCoefficients;
    Texture atlas[3];
    ComPtr<ID3D11ShaderResourceView> previousField;
    std::string previousMap;
    float previousProjection[4]{},previousView[4][4]{},previousEye[3]{};
    UINT width=0,height=0,history=2,result=2;
    uint64_t previousKey=0;
    ULONGLONG retryAt=0;
    bool initialized=false,refused=false,valid=false,blended=false,shadowFading=false;

    static void hash(uint64_t &key,const void *data,size_t bytes) {
        const auto *p=static_cast<const unsigned char *>(data);
        for (size_t i=0;i<bytes;++i) key=(key^p[i])*1099511628211ull;
    }
    static void hashSource(uint64_t &key,const float (&rows)[256][4],ID3D11ShaderResourceView *shadow,uint64_t revision) {
        hash(key,&shadow,sizeof shadow);hash(key,&revision,sizeof revision);
        for (const auto &span:{std::pair{0,7},std::pair{11,6},std::pair{26,2},std::pair{31,1},std::pair{59,1},std::pair{116,38}})
            hash(key,rows[span.first],span.second*sizeof rows[0]);
        hash(key,rows[24],sizeof(float));
    }

    bool prepare(ID3D11Device *d,UINT w,UINT h,float range) {
        if (refused || GetTickCount64()<retryAt || !std::isfinite(range) || range<128 || range>4000) return false;
        if (!initialized) {
            constexpr UINT support=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|
                D3D11_FORMAT_SUPPORT_RENDER_TARGET|D3D11_FORMAT_SUPPORT_BLENDABLE;
            UINT found=0;
            constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (FAILED(d->CheckFormatSupport(format,&found)) || (found&support)!=support) {refused=true;return false;}
            D3D11_BLEND_DESC blend{};
            auto &target=blend.RenderTarget[0];target.BlendEnable=TRUE;target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            target.SrcBlend=target.DestBlend=target.SrcBlendAlpha=target.DestBlendAlpha=D3D11_BLEND_ONE;
            target.BlendOp=target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
            initialized=SUCCEEDED(d->CreateBlendState(&blend,&addCoefficients)) &&
                injection[0][0].create(d,bytes_VolumeInjectQuiet) && injection[0][1].create(d,bytes_VolumeInject) &&
                injection[1][0].create(d,bytes_VolumeInjectActorQuiet) && injection[1][1].create(d,bytes_VolumeInjectActor) &&
                injection[2][0].create(d,bytes_VolumeInjectAmbientQuiet) && injection[2][1].create(d,bytes_VolumeInjectAmbient) &&
                temporal.create(d,bytes_VolumeTemporal) && firstPrefix.create(d,bytes_VolumePrefixFirst) &&
                prefix.create(d,bytes_VolumePrefix) && resolve.create(d,bytes_VolumeResolve);
            if (!initialized) {refused=true;return false;}
        }
        const UINT aw=8*((w+15)/16),ah=8*((h+15)/16);
        if (!aw || !ah || aw>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || ah>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
        if (width==aw && height==ah) return true;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIAdapter3> memory;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        const uint64_t bytes=uint64_t(aw)*ah*3*8;
        if (SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
            SUCCEEDED(adapter.As(&memory)) &&
            SUCCEEDED(memory->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)) && info.Budget &&
            (info.CurrentUsage>=info.Budget || bytes>info.Budget-info.CurrentUsage)) {
            retryAt=GetTickCount64()+1000;
            return false;
        }
        constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Texture next[3];
        for (auto &target:next) if (!target.create(d,aw,ah,format,format,{1,0},true)) {
            retryAt=GetTickCount64()+1000;return false;
        }
        std::move(std::begin(next),std::end(next),std::begin(atlas));
        width=aw;height=ah;previousField.Reset();previousKey=0;
        return true;
    }

    bool compatible(ID3D11ShaderResourceView *field,const char *map) const {
        return previousField.Get()==field && previousMap==(map?map:"");
    }

    bool tracksCamera(const float (*rows)[4]) const {
        float travel=0;
        for (unsigned i=0;i<3;++i) {
            const float distance=rows[6][i]-previousEye[i];
            travel+=distance*distance;
        }
        return !previousMap.empty() && travel<=40.f*40.f &&
            !std::memcmp(rows[1],previousProjection,3*sizeof(float));
    }

    void record(const float (&rows)[256][4],ID3D11ShaderResourceView *field,const char *map,uint64_t key,bool reproject) {
        previousField=field;previousMap=map?map:"";previousKey=key;blended=reproject;valid=true;
        std::copy_n(rows[1],3,previousProjection);previousProjection[3]=rows[155][0];
        std::copy_n(rows[6],3,previousEye);
        for (unsigned j=0;j<3;++j) {
            previousView[3][j]=0;
            for (unsigned i=0;i<3;++i) {
                previousView[i][j]=rows[3+j][i];
                previousView[3][j]-=previousEye[i]*previousView[i][j];
            }
        }
        previousView[3][3]=1;
    }

    unsigned raw() const { return (history+1)%3; }

    // The caller supplies the same medium and per-source registers as the direct march.
    void grid(float (&rows)[256][4],float range) const {
        rows[154][0]=float(width/8);rows[154][1]=float(height/8);
        rows[154][2]=1.f/width;rows[154][3]=1.f/height;
        rows[155][0]=range;
    }
    void inject(ID3D11DeviceContext *ctx,ID3D11Buffer *constants,float (&rows)[256][4],unsigned source,bool actor,
                ID3D11BlendState *addSource,ID3D11ShaderResourceView *const *maps,ID3D11ShaderResourceView *field,
                ID3D11ShaderResourceView *clouds,ID3D11ShaderResourceView *noise) {
        const auto &pass=injection[rows[127][3]>0?(actor?1:0):2][noise?1:0];
        ctx->OMSetBlendState(source?addSource:nullptr,nullptr,~0u);
        rows[155][3]=NorthlightAtmosphere::FirstSample;ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
        pass.draw(ctx,atlas[raw()].rtv.Get(),width,height,nullptr,nullptr,nullptr,nullptr,maps,nullptr,field,clouds,noise);
        if (noise) {
            ctx->OMSetBlendState(source?addSource:addCoefficients.Get(),nullptr,~0u);
            rows[155][3]=NorthlightAtmosphere::SecondSample;ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
            pass.draw(ctx,atlas[raw()].rtv.Get(),width,height,nullptr,nullptr,nullptr,nullptr,maps,nullptr,field,clouds,noise);
        }
    }
    void finish(ID3D11DeviceContext *ctx,ID3D11Buffer *constants,float (&rows)[256][4],bool reuse,bool reproject,
                ID3D11RenderTargetView *target,UINT w,UINT h,ID3D11ShaderResourceView *depth,
                ID3D11SamplerState *linear,ID3D11SamplerState *point) {
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->PSSetSamplers(0,1,&linear);
        if (!reuse) {
            if (reproject) {
                const unsigned dest=(history+2)%3;
                std::memcpy(rows[53],previousView,sizeof previousView);
                std::copy_n(previousProjection,4,rows[156]);
                rows[155][2]=.85f;
                ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
                ctx->PSSetSamplers(2,1,&linear);
                temporal.draw(ctx,atlas[dest].rtv.Get(),width,height,atlas[raw()].srv.Get(),nullptr,atlas[history].srv.Get());
                ctx->PSSetSamplers(2,1,&point);
                rows[155][2]=0;
                history=dest;
            } else history=raw();
            unsigned source=history;
            const unsigned scratch[]={(history+2)%3,(history+1)%3};
            for (unsigned step=0;step<6;++step) {
                const unsigned dest=scratch[step&1];
                rows[155][1]=float(1u<<step);ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
                (step?prefix:firstPrefix).draw(ctx,atlas[dest].rtv.Get(),width,height,atlas[source].srv.Get(),nullptr,nullptr);
                source=dest;
            }
            result=source;
        }
        rows[155][1]=0;ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
        resolve.draw(ctx,target,w,h,atlas[result].srv.Get(),depth,nullptr);
        ctx->PSSetSamplers(0,1,&point);
    }
};
}
