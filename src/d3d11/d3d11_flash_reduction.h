#pragma once
#include "SkyFlashPeak.h"
#include "aurora_angular_integrate.h"

namespace nl11 {
// CPU lamp selection and shadows need this frame's lightning. Reduce all
// captured cubes before one synchronous map. A missing resource or failed
// map leaves the original cubes available for a CPU scan.
struct FlashReduction {
    static constexpr UINT Size=64,Faces=5,Limit=NorthlightParticleLights::FlashDrawLimit;
    struct Peak { UINT r,g,b,index; };
    using Sample=NorthlightParticleLights::Sample;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Buffer> results,staging;
    ComPtr<ID3D11UnorderedAccessView> outputs[Limit];

    bool init(ID3D11Device *dev) {
        if(dev->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
        FlashReduction next;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=Limit*Faces*sizeof(Peak);b.StructureByteStride=sizeof(Peak);
        b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        if(FAILED(dev->CreateComputeShader(bytes_SkyFlashPeak,sizeof bytes_SkyFlashPeak,nullptr,&next.shader)) ||
           FAILED(dev->CreateBuffer(&b,nullptr,&next.results)))return false;
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
        view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;view.Buffer.NumElements=Faces;
        for(UINT i=0;i<Limit;++i) {
            view.Buffer.FirstElement=i*Faces;
            if(FAILED(dev->CreateUnorderedAccessView(next.results.Get(),&view,&next.outputs[i])))return false;
        }
        b.BindFlags=b.MiscFlags=b.StructureByteStride=0;
        b.Usage=D3D11_USAGE_STAGING;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&next.staging)))return false;
        *this=std::move(next);return true;
    }

    bool submit(ID3D11DeviceContext1 *ctx,ID3DDeviceContextState *state,
                ID3D11ShaderResourceView *const *inputs,UINT count) const {
        if(!shader || !state || !count || count>Limit || !inputs)return false;
        for(UINT i=0;i<count;++i)if(!inputs[i])return false;
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(state,&previous);
        ctx->ClearState();
        ctx->CSSetShader(shader.Get(),nullptr,0);
        for(UINT i=0;i<count;++i) {
            ctx->CSSetShaderResources(0,1,inputs+i);
            ctx->CSSetUnorderedAccessViews(0,1,outputs[i].GetAddressOf(),nullptr);
            ctx->Dispatch(Faces,1,1);
        }
        ctx->ClearState();
        const D3D11_BOX range{0,0,0,UINT(count*Faces*sizeof(Peak)),1,1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,results.Get(),0,&range);
        ctx->SwapDeviceContextState(previous.Get(),nullptr);
        return true;
    }

    static Sample finish(const Peak *peaks) {
        using namespace NorthlightAuroraAngular;
        Sample sample{};
        UINT best=0;
        for(UINT face=0;face<Faces;++face) {
            const auto &p=peaks[face];
            const UINT v=std::max({p.r,p.g,p.b});
            if(v<=best)continue;
            best=v;
            const auto d=direction(face,2.f*((p.index%Size)+.5f)/Size-1.f,1.f-2.f*((p.index/Size)+.5f)/Size);
            std::copy(d.begin(),d.end(),sample.position);
            auto emit=[](UINT h){return std::min(16.f,halfToFloat(std::uint16_t(h)));};
            sample.rgb[0]=emit(p.r);sample.rgb[1]=emit(p.g);sample.rgb[2]=emit(p.b);sample.brightest=emit(best);
        }
        return sample;
    }
};
}
