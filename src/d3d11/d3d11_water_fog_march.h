#pragma once
#include <array>
#include <vector>

namespace nl11 {
template<class Pass> struct WaterFogMarch {
    enum class Filter { None, Horizontal, Vertical };
    struct Step {
        const Pass *pass;
        Filter filter;
        float rows[256][4];
        std::array<ComPtr<ID3D11ShaderResourceView>,16> views;
        std::array<ComPtr<ID3D11SamplerState>,16> samplers;
        ComPtr<ID3D11ShaderResourceView> previousShadow;
        ComPtr<ID3D11BlendState> blend;
    };
    // At most two celestial sources, one bank, two spatial filters and one lamp pass.
    std::vector<Step> steps;
    bool spatial=false;

    void clear() { steps.clear();spatial=false; }

    void remember(ID3D11DeviceContext *ctx,const Pass &pass,const float (*rows)[4],Filter filter=Filter::None) {
        if (steps.empty()) steps.reserve(6);
        auto &step=steps.emplace_back();
        step.pass=&pass;step.filter=filter;
        std::memcpy(step.rows,rows,sizeof step.rows);
        ID3D11ShaderResourceView *views[16];ID3D11SamplerState *samplers[16];
        ctx->PSGetShaderResources(0,16,views);ctx->PSGetSamplers(0,16,samplers);
        for (unsigned i=0;i<16;++i) {
            step.views[i].Attach(views[i]);step.samplers[i].Attach(samplers[i]);
        }
        ctx->PSGetShaderResources(47,1,step.previousShadow.GetAddressOf());
        ctx->OMGetBlendState(step.blend.GetAddressOf(),nullptr,nullptr);
        spatial|=filter!=Filter::None;
    }

    template<class Texture> void draw(ID3D11DeviceContext *ctx,ID3D11Buffer *constants,ID3D11Buffer *lamps,
            ID3D11ShaderResourceView *depth,Texture &medium,Texture &scratch,UINT w,UINT h) const {
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};ctx->RSSetViewports(1,&viewport);
        ctx->PSSetConstantBuffers(1,1,&lamps);
        for (const auto &step:steps) {
            ID3D11ShaderResourceView *views[16]{};ID3D11SamplerState *samplers[16];
            ctx->PSSetShaderResources(0,16,views);
            for (unsigned i=0;i<16;++i) {
                views[i]=step.views[i].Get();samplers[i]=step.samplers[i].Get();
            }
            if (step.pass->depth>=0) views[step.pass->depth]=depth;
            const bool horizontal=step.filter==Filter::Horizontal;
            if (step.filter!=Filter::None) views[step.pass->scene]=(horizontal?medium:scratch).srv.Get();
            ctx->OMSetRenderTargets(1,(horizontal?scratch:medium).rtv.GetAddressOf(),nullptr);
            ctx->OMSetBlendState(step.blend.Get(),nullptr,~0u);
            ctx->PSSetShaderResources(0,16,views);ctx->PSSetShaderResources(47,1,step.previousShadow.GetAddressOf());
            ctx->PSSetSamplers(0,16,samplers);ctx->UpdateSubresource(constants,0,nullptr,step.rows,0,0);
            ctx->PSSetShader(step.pass->shader.Get(),nullptr,0);ctx->Draw(3,0);
        }
    }
};
}
