#pragma once
#include "MaterialHull.h"
#include "MaterialDomain.h"

namespace nl11 {
constexpr GUID materialVertexLayout={0x0ad7335a,0x6d47,0x4d87,{0xaa,0x71,0x02,0xe9,0xe2,0x8f,0xc5,0x3a}};
inline bool materialVertexSignature(const void *code,size_t size) {
    ComPtr<ID3D11ShaderReflection> reflection;
    if (FAILED(D3DReflect(code,size,IID_PPV_ARGS(&reflection)))) return false;
    D3D11_SHADER_DESC desc{};
    if (FAILED(reflection->GetDesc(&desc)) || desc.OutputParameters!=14) return false;
    unsigned fields=0;
    for (unsigned i=0;i<desc.OutputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if (FAILED(reflection->GetOutputParameterDesc(i,&p)) || p.ComponentType!=D3D_REGISTER_COMPONENT_FLOAT32) return false;
        unsigned slot=14;
        if (!_stricmp(p.SemanticName,"SV_Position") && !p.SemanticIndex) slot=0;
        if (!_stricmp(p.SemanticName,"COLOR") && p.SemanticIndex<2) slot=1+p.SemanticIndex;
        if (!_stricmp(p.SemanticName,"TEXCOORD") && p.SemanticIndex<8) slot=3+p.SemanticIndex;
        if (!_stricmp(p.SemanticName,"FOG") && !p.SemanticIndex) slot=11;
        if (!_stricmp(p.SemanticName,"SV_ClipDistance") && p.SemanticIndex<2) slot=12+p.SemanticIndex;
        if (slot>=14 || p.Mask!=(slot==13?3:15)) return false;
        fields|=1u<<slot;
    }
    return fields==0x3fff;
}

struct Displacement {
    ComPtr<ID3D11HullShader> hull;
    ComPtr<ID3D11DomainShader> domain;
    float settings[2][3]={{.12f,12,4},{.03f,8,2}};
    unsigned draws=0;
    bool init(ID3D11Device *dev) {
        return SUCCEEDED(dev->CreateHullShader(bytes_MaterialHull,sizeof bytes_MaterialHull,nullptr,&hull)) &&
               SUCCEEDED(dev->CreateDomainShader(bytes_MaterialDomain,sizeof bytes_MaterialDomain,nullptr,&domain));
    }
    bool draw(ID3D11DeviceContext1 *ctx,const DrawCall &call,ID3D11Buffer *params,
              ID3D11ShaderResourceView *(&views)[5],const MaterialLayout &layout) {
        if (!hull || !domain || layout.blend>=4) return false;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->IAGetPrimitiveTopology(&topology);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return false;
        ComPtr<ID3D11VertexShader> vs; ctx->VSGetShader(&vs,nullptr,nullptr);
        bool compatible=false; UINT size=sizeof compatible;
        if (!vs || FAILED(vs->GetPrivateData(materialVertexLayout,&size,&compatible)) || !compatible) return false;
        ComPtr<ID3D11DepthStencilState> depth; ctx->OMGetDepthStencilState(&depth,nullptr);
        if (depth) {
            D3D11_DEPTH_STENCIL_DESC z{}; depth->GetDesc(&z);
            if (!z.DepthEnable || !z.DepthWriteMask || (z.DepthFunc!=D3D11_COMPARISON_LESS && z.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL)) return false;
        }
        ComPtr<ID3D11HullShader> hs; ComPtr<ID3D11DomainShader> ds; ComPtr<ID3D11GeometryShader> gs;
        ctx->HSGetShader(&hs,nullptr,nullptr);ctx->DSGetShader(&ds,nullptr,nullptr);ctx->GSGetShader(&gs,nullptr,nullptr);
        if (hs || ds || gs) return false;
        ID3D11SamplerState *samplers[5]{},*savedSamplers[5]{};
        ctx->PSGetSamplers(0,layout.layers,samplers);
        if (layout.blend==1 || layout.blend==2) {
            ctx->PSGetShaderResources(layout.layers,1,&views[4]);
            ctx->PSGetSamplers(layout.layers,1,&samplers[4]);
        }
        const bool ready=(layout.blend!=1 && layout.blend!=2) || (views[4] && samplers[4]);
        if (ready) {
            ID3D11ShaderResourceView *savedViews[5]{};
            ctx->DSGetShaderResources(0,5,savedViews);ctx->DSGetSamplers(0,5,savedSamplers);
            ComPtr<ID3D11Buffer> oldHS,oldDS,oldClip,clip;
            UINT hsStart,hsCount,dsStart,dsCount,clipStart,clipCount,oldClipStart,oldClipCount;
            ctx->VSGetConstantBuffers1(1,1,&clip,&clipStart,&clipCount);ctx->DSGetConstantBuffers1(1,1,&oldClip,&oldClipStart,&oldClipCount);
            ctx->HSGetConstantBuffers1(2,1,&oldHS,&hsStart,&hsCount);ctx->DSGetConstantBuffers1(2,1,&oldDS,&dsStart,&dsCount);
            ctx->HSSetConstantBuffers(2,1,&params);ctx->DSSetConstantBuffers(2,1,&params);
            ctx->DSSetConstantBuffers1(1,1,clip.GetAddressOf(),&clipStart,&clipCount);
            ctx->HSSetShader(hull.Get(),nullptr,0);ctx->DSSetShader(domain.Get(),nullptr,0);
            ctx->DSSetShaderResources(0,5,views);ctx->DSSetSamplers(0,5,samplers);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
            call.submit(ctx); ++draws;
            ctx->IASetPrimitiveTopology(topology);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
            ctx->HSSetConstantBuffers1(2,1,oldHS.GetAddressOf(),&hsStart,&hsCount);
            ctx->DSSetConstantBuffers1(2,1,oldDS.GetAddressOf(),&dsStart,&dsCount);
            ctx->DSSetConstantBuffers1(1,1,oldClip.GetAddressOf(),&oldClipStart,&oldClipCount);
            ctx->DSSetShaderResources(0,5,savedViews);ctx->DSSetSamplers(0,5,savedSamplers);
            for (auto *view:savedViews) if (view) view->Release();
            for (auto *sampler:savedSamplers) if (sampler) sampler->Release();
        }
        if (views[4]) {views[4]->Release();views[4]=nullptr;}
        for (auto *sampler:samplers) if (sampler) sampler->Release();
        return ready;
    }
};
}
