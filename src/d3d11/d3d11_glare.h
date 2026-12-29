#pragma once
#include "celestial_glow.h"
#include "d3d11_sky_outputs.h"
#include "PlanetAnchor.h"
#include "PlanetGlareVS.h"
#include "PlanetGlarePS.h"

namespace nl11 {
struct PlanetGlare {
    ComPtr<ID3D11GeometryShader> capture;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> anchors[2];
    ComPtr<ID3D11ShaderResourceView> anchorViews[2];
    ComPtr<ID3D11BlendState> screen,add,over,block;
    ComPtr<ID3D11RenderTargetView> skyTarget;
    Texture mask,resolved;
    unsigned captured=0;
    bool layered=false,valid=true;

    bool init(ID3D11Device *d) {
        D3D11_SO_DECLARATION_ENTRY stream[]={{0,"TEXCOORD",0,0,4,0},{0,"TEXCOORD",1,0,4,0},
            {0,"TEXCOORD",2,0,4,0},{0,"COLOR",0,0,4,0}};
        const UINT stride=64;
        if (FAILED(d->CreateGeometryShaderWithStreamOutput(bytes_PlanetAnchor,sizeof bytes_PlanetAnchor,stream,4,
                &stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&capture)) ||
            FAILED(d->CreateVertexShader(bytes_PlanetGlareVS,sizeof bytes_PlanetGlareVS,nullptr,&vs)) ||
            FAILED(d->CreatePixelShader(bytes_PlanetGlarePS,sizeof bytes_PlanetGlarePS,nullptr,&ps))) return false;
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth=stride; desc.BindFlags=D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_SHADER_RESOURCE;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        view.ViewDimension=D3D11_SRV_DIMENSION_BUFFER; view.Buffer.NumElements=4;
        for (int i=0;i<2;++i)
            if (FAILED(d->CreateBuffer(&desc,nullptr,&anchors[i])) ||
                FAILED(d->CreateShaderResourceView(anchors[i].Get(),&view,&anchorViews[i]))) return false;
        D3D11_BLEND_DESC blend{};
        auto &rt=blend.RenderTarget[0]; rt.BlendEnable=TRUE; rt.RenderTargetWriteMask=7;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha=D3D11_BLEND_ZERO; rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.SrcBlend=D3D11_BLEND_INV_DEST_COLOR; rt.DestBlend=D3D11_BLEND_ONE;
        if (FAILED(d->CreateBlendState(&blend,&screen))) return false;
        rt.SrcBlend=D3D11_BLEND_ONE;
        if (FAILED(d->CreateBlendState(&blend,&add))) return false;
        rt.SrcBlend=D3D11_BLEND_ZERO; rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        if (FAILED(d->CreateBlendState(&blend,&over))) return false;
        rt.DestBlend=D3D11_BLEND_ZERO;
        return SUCCEEDED(d->CreateBlendState(&blend,&block));
    }
    void beginFrame() {captured=0; layered=false; valid=true; skyTarget.Reset();}
    void anchor(ID3D11DeviceContext *ctx,const DrawCall &call,unsigned body) {
        // Leave an application's stream-output offsets and query state intact.
        ComPtr<ID3D11GeometryShader> gs; ctx->GSGetShader(&gs,nullptr,nullptr);
        if (gs || !block || !valid || hasPredication(ctx)) return;
        ID3D11Buffer *streams[D3D11_SO_BUFFER_SLOT_COUNT]{};
        ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,streams);
        bool busy=false;
        for (auto *stream:streams) if (stream) {stream->Release(); busy=true;}
        if (busy) return;
        ComPtr<ID3D11RenderTargetView> target; ctx->OMGetRenderTargets(1,&target,nullptr);
        if (!target || (skyTarget && target!=skyTarget)) return;
        skyTarget=std::move(target);
        UINT offset=0;
        ctx->GSSetShader(capture.Get(),nullptr,0); ctx->SOSetTargets(1,anchors[body].GetAddressOf(),&offset);
        call.submit(ctx);
        ctx->SOSetTargets(0,nullptr,nullptr); ctx->GSSetShader(nullptr,nullptr,0);
        captured|=1u<<body;
    }
    // The native sky order is planets, additive sky dome, cloud dome, then
    // blended skyboxes. Replay their original pixel shaders and raster coverage.
    void skyLayer(ID3D11Device *d,ID3D11DeviceContext *ctx,const DrawCall &call) {
        if (!captured || !valid) return;
        ComPtr<ID3D11RenderTargetView> target; ComPtr<ID3D11DepthStencilView> depth;
        const bool eligible=skyDrawTargets(d,ctx,target,depth);
        if (target!=skyTarget) return;
        // An unobserved occluder makes the transmission mask incomplete.
        if (!eligible) {valid=false; return;}
        ComPtr<ID3D11BlendState> blend; float factors[4]{}; UINT sampling=~0u;
        ctx->OMGetBlendState(&blend,factors,&sampling);
        D3D11_BLEND_DESC b{}; if (blend) blend->GetDesc(&b);
        const auto &rt=b.RenderTarget[0];
        if (blend && !(rt.RenderTargetWriteMask&7)) return;
        if (rt.BlendEnable && rt.BlendOp==D3D11_BLEND_OP_ADD && rt.DestBlend==D3D11_BLEND_ONE) return;
        const bool alpha=rt.BlendEnable && rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
        if (rt.BlendEnable && (rt.BlendOp!=D3D11_BLEND_OP_ADD || (!alpha && rt.DestBlend!=D3D11_BLEND_ZERO))) {
            valid=false; return;
        }
        if (depth) {
            ComPtr<ID3D11DepthStencilState> zs; ctx->OMGetDepthStencilState(&zs,nullptr);
            D3D11_DEPTH_STENCIL_DESC z{}; if (zs) zs->GetDesc(&z);
            if (!zs || (z.DepthEnable && z.DepthWriteMask) || (z.StencilEnable && z.StencilWriteMask)) {valid=false; return;}
        }
        if (!layered) {
            ComPtr<ID3D11Resource> resource; target->GetResource(&resource);
            ComPtr<ID3D11Texture2D> texture; if (FAILED(resource.As(&texture))) {valid=false; return;}
            D3D11_TEXTURE2D_DESC desc{},old{}; texture->GetDesc(&desc);
            if (mask.texture) mask.texture->GetDesc(&old);
            if (old.Width!=desc.Width || old.Height!=desc.Height || old.SampleDesc.Count!=desc.SampleDesc.Count ||
                old.SampleDesc.Quality!=desc.SampleDesc.Quality) {
                Texture next,resolve; constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
                if (!next.create(d,desc.Width,desc.Height,format,format,desc.SampleDesc,true) ||
                    (desc.SampleDesc.Count>1 && !resolve.create(d,desc.Width,desc.Height,format,format,{1,0},false))) {valid=false; return;}
                mask=std::move(next); resolved=std::move(resolve);
            }
            const float clear[]={1,1,1,1}; ctx->ClearRenderTargetView(mask.rtv.Get(),clear); layered=true;
        }
        ctx->OMSetRenderTargets(1,mask.rtv.GetAddressOf(),depth.Get());
        ctx->OMSetBlendState(alpha?over.Get():block.Get(),factors,sampling); call.submit(ctx);
        ctx->OMSetBlendState(blend.Get(),factors,sampling); ctx->OMSetRenderTargets(1,target.GetAddressOf(),depth.Get());
    }
    bool render(ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *target,
                const float tint[2][3],const float strength[2],ID3D11ShaderResourceView *moonArt,bool hdr) {
        if (!captured || !valid || target!=skyTarget.Get()) return false;
        auto &t=renderer.targets;
        auto *depth=t.samples.Count>1?t.resolved.srv.Get():t.depth.srv.Get();
        if (!depth || !t.w || !t.h) return false;
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (layered && resolved.srv)
            ctx->ResolveSubresource(resolved.texture.Get(),0,mask.texture.Get(),0,DXGI_FORMAT_R8G8B8A8_UNORM);
        if (hdr) {
            ComPtr<ID3D11Resource> source; target->GetResource(&source);
            if (t.samples.Count>1) ctx->ResolveSubresource(t.scene.texture.Get(),0,source.Get(),0,t.colorFormat);
            else ctx->CopyResource(t.scene.texture.Get(),source.Get());
        }
        ID3D11ShaderResourceView *inputs[]={depth,layered?(resolved.srv?resolved.srv.Get():mask.srv.Get()):nullptr,moonArt,hdr?t.scene.srv.Get():nullptr};
        ctx->PSSetShaderResources(1,4,inputs);
        ctx->VSSetShaderResources(1,1,inputs);
        ctx->PSSetSamplers(0,1,renderer.linear.GetAddressOf());
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,renderer.constants.GetAddressOf()); ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D11_VIEWPORT viewport{0,0,float(t.w),float(t.h),0,1}; ctx->RSSetViewports(1,&viewport);
        ctx->OMSetRenderTargets(1,&target,nullptr); ctx->OMSetBlendState(hdr?add.Get():screen.Get(),nullptr,~0u);
        for (unsigned i=0;i<2;++i) if (captured&(1u<<i)) {
            float c[256][4]{};
            std::copy_n(tint[i],3,c[0]); c[0][3]=strength[i];
            c[1][0]=float(i); c[1][1]=float(layered); c[1][2]=float(hdr); c[1][3]=NorthlightCelestialGlow::SunTailWeight;
            NorthlightCelestialGlow::emissionRow(c[2],i!=0);
            if(!i){
                c[3][0]=float(t.w);c[3][1]=float(t.h);
                const auto& pattern=NorthlightCelestialHalo::solarPattern();
                for(unsigned j=0;j<pattern.size();++j)std::copy_n(pattern[j].data(),2,c[4+j]);
            }
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->VSSetShaderResources(0,1,anchorViews[i].GetAddressOf()); ctx->Draw(4,0);
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
