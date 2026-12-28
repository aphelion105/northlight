#pragma once
#include "d3d11_contact.h"
#include "heat_shimmer.h"
#include "HeatShimmer.h"

namespace nl11 {
inline void renderHeatShimmer(ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                              ID3D11PixelShader *shader,NorthlightHeat::Frame &heat,ID3D11ShaderResourceView *magma,
                              ID3D11ShaderResourceView *names,ID3D11ShaderResourceView *other) {
    const auto &t=renderer.targets;
    const bool ms=t.samples.Count>1;
    heat.data[2][2]=names?float(t.samples.Count):0.f;
    heat.data[3][1]=other?1.f:0.f;
    ComPtr<ID3DDeviceContextState> previous;
    ctx->SwapDeviceContextState(renderer.state.Get(),&previous);ctx->ClearState();
    ComPtr<ID3D11Resource> src;color->GetResource(&src);
    if (ms) ctx->ResolveSubresource(t.scene.texture.Get(),0,src.Get(),0,t.colorFormat);
    else ctx->CopyResource(t.scene.texture.Get(),src.Get());
    float rows[256][4]{};
    std::memcpy(rows,heat.data,sizeof heat.data);
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,rows,0,0);
    ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
    ID3D11ShaderResourceView *inputs[]={t.scene.srv.Get(),ms?t.resolved.srv.Get():t.depth.srv.Get(),
        magma,ms?nullptr:names,ms?names:nullptr,other};
    ctx->PSSetShaderResources(0,6,inputs);
    ctx->PSSetSamplers(0,1,renderer.linear.GetAddressOf());
    const D3D11_VIEWPORT vp{0,0,float(t.w),float(t.h),0,1};ctx->RSSetViewports(1,&vp);
    ctx->OMSetRenderTargets(1,&color,nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->PSSetShader(shader,nullptr,0);
    ctx->Draw(3,0);
    ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
}
}
