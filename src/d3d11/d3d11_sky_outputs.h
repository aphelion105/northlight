#pragma once
#include "d3d11_predication.h"

namespace nl11 {
// The sky passes temporarily replace the client's outputs and restore only
// RTV0 and the DSV. Leave draws with sparse MRTs or pixel UAVs untouched.
inline bool skyDrawTargets(ID3D11Device *dev,ID3D11DeviceContext *ctx,
                           ComPtr<ID3D11RenderTargetView> &color,ComPtr<ID3D11DepthStencilView> &depth) {
    ID3D11RenderTargetView *targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,&depth);
    color.Attach(targets[0]);
    bool extra=false;
    for (UINT i=1;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)
        if (targets[i]) { extra=true; targets[i]->Release(); }
    if (extra || hasPredication(ctx)) return false;
    ID3D11UnorderedAccessView *uavs[D3D11_1_UAV_SLOT_COUNT]{};
    const UINT count=dev->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_1?D3D11_1_UAV_SLOT_COUNT:D3D11_PS_CS_UAV_REGISTER_COUNT;
    ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,count,uavs);
    for (auto *uav:uavs) if (uav) { extra=true; uav->Release(); }
    return !extra;
}
}
