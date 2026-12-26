#pragma once
#include "d3d11_native_lights.h"

namespace nl11 {
struct MenuPointShadow {
    static constexpr unsigned Slots=4;
    NativeLighting transfer;
    ComPtr<ID3D11SamplerState> compare;
    ComPtr<ID3D11BlendState> subtract,erase,eraseCoverage;
    ComPtr<ID3D11DepthStencilState> readDepth[8];
    ComPtr<ID3D11ShaderResourceView> delta;
    std::array<ComPtr<ID3D11RenderTargetView>,Slots> layers;
    D3D11_TEXTURE2D_DESC dims{};
    std::array<NorthlightLocalLights::Light,Slots> lights{},recent{};
    NorthlightPointShadow::Picks pick;
    LampConstants lamps;
    std::string scene;
    std::array<unsigned,Slots> matched{};
    unsigned captures=0,recentCount=0,allocated=0,bankDraws=0,bankSlots=0,erasedDraws=0;
    const char *rejection=nullptr;

    bool init(ID3D11Device1 *dev) {
        transfer.init(dev);
        if (!transfer.partial) return false;
        D3D11_BLEND_DESC blend{};
        auto &target=blend.RenderTarget[0]; target.BlendEnable=TRUE; target.RenderTargetWriteMask=7;
        target.SrcBlend=target.DestBlend=D3D11_BLEND_ONE; target.BlendOp=D3D11_BLEND_OP_REV_SUBTRACT;
        target.SrcBlendAlpha=target.DestBlendAlpha=D3D11_BLEND_ZERO; target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        if (FAILED(dev->CreateBlendState(&blend,&subtract))) return false;
        target.SrcBlend=target.DestBlend=D3D11_BLEND_ZERO; target.BlendOp=D3D11_BLEND_OP_ADD;
        if (FAILED(dev->CreateBlendState(&blend,&erase))) return false;
        blend.AlphaToCoverageEnable=TRUE;
        if (FAILED(dev->CreateBlendState(&blend,&eraseCoverage))) return false;
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
        return SUCCEEDED(dev->CreateSamplerState(&sampler,&compare));
    }

    void begin(ID3D11DeviceContext *ctx,const MenuFrame &frame) {
        if (scene!=frame.key) { scene=frame.key; recentCount=0; }
        captures=bankDraws=bankSlots=erasedDraws=0; matched={}; rejection=nullptr;
        lights=recent; pick.count=recentCount; recentCount=0;
        const float zero[4]{};
        for (unsigned i=0;i<allocated;++i) ctx->ClearRenderTargetView(layers[i].Get(),zero);
    }

    static void add(std::array<NorthlightLocalLights::Light,Slots> &array,unsigned &count,const NorthlightLocalLights::Light &light) {
        for (unsigned i=0;i<count;++i) {
            auto &old=array[i];
            // A lamp can change intensity between frames. Collapse all candidates
            // that could match the same native slot before allocating cube layers.
            if (std::abs(old.position[0]-light.position[0])<=.01f && std::abs(old.position[1]-light.position[1])<=.01f &&
                std::abs(old.position[2]-light.position[2])<=.01f &&
                NorthlightNativeDirect::close(old.attenuationEnd,light.attenuationEnd,.0002f) &&
                NorthlightEquipmentLights::hueClose(old.diffuse,light.diffuse)) { old=light; return; }
        }
        if (count<Slots) array[count++]=light;
    }
    void observe(const MenuFrame &frame,const float *bank,unsigned slots,bool first) {
        bankDraws+=unsigned(slots!=0); bankSlots+=slots;
        NorthlightEquipmentLights::Native value[4]; bool valid[4];
        NorthlightEquipmentLights::decodeBank(bank,slots,frame.world[3],frame.world[6],value,valid);
        for (unsigned i=0;i<4;++i) if (valid[i]) {
            auto light=NorthlightEquipmentLights::light(value[i],1,1);
            light.flags=NorthlightLocalLights::CastShadow;
            add(recent,recentCount,light);
            if (first) add(lights,pick.count,light);
        }
        for (unsigned i=0;i<pick.count;++i) pick.index[i]=int(i);
    }

    bool prepare(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const MenuFrame &frame) {
        D3D11_DEPTH_STENCIL_VIEW_DESC view{}; frame.depth->GetDesc(&view);
        if (view.Flags || (view.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2DMS &&
            (view.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice))) return false;
        ComPtr<ID3D11Resource> res; ComPtr<ID3D11Texture2D> texture;
        frame.depth->GetResource(&res);
        if (FAILED(res.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        if (desc.ArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count>8) return false;
        if (delta && allocated>=pick.count && dims.Width==desc.Width && dims.Height==desc.Height &&
            dims.SampleDesc.Count==desc.SampleDesc.Count && dims.SampleDesc.Quality==desc.SampleDesc.Quality) return true;
        desc.ArraySize=pick.count;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        desc.Usage=D3D11_USAGE_DEFAULT; desc.MiscFlags=desc.CPUAccessFlags=0;
        texture.Reset();
        if (FAILED(dev->CreateTexture2D(&desc,nullptr,&texture))) return false;
        const bool msaa=desc.SampleDesc.Count>1;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format=desc.Format;
        if (msaa) { srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY; srv.Texture2DMSArray.ArraySize=desc.ArraySize; }
        else { srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY; srv.Texture2DArray.ArraySize=desc.ArraySize; srv.Texture2DArray.MipLevels=1; }
        ComPtr<ID3D11ShaderResourceView> next;
        if (FAILED(dev->CreateShaderResourceView(texture.Get(),&srv,&next))) return false;
        std::array<ComPtr<ID3D11RenderTargetView>,Slots> views;
        const float zero[4]{};
        for (unsigned i=0;i<pick.count;++i) {
            D3D11_RENDER_TARGET_VIEW_DESC rtv{}; rtv.Format=desc.Format;
            if (msaa) {
                rtv.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY;
                rtv.Texture2DMSArray.FirstArraySlice=i; rtv.Texture2DMSArray.ArraySize=1;
            } else {
                rtv.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                rtv.Texture2DArray.FirstArraySlice=i; rtv.Texture2DArray.ArraySize=1;
            }
            if (FAILED(dev->CreateRenderTargetView(texture.Get(),&rtv,views[i].GetAddressOf()))) return false;
            ctx->ClearRenderTargetView(views[i].Get(),zero);
        }
        dims=desc; allocated=pick.count; delta=std::move(next); layers=std::move(views);
        return true;
    }

    template<class Rows> void record(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const MenuFrame &frame,
                                    const DrawCall &draw,ID3D11Buffer *native,const Rows &rows,unsigned slots,UINT constants,UINT nativeFirst=0) {
        if (rejection || !pick.count) return;
        D3D11_VIEWPORT viewport{}; ComPtr<ID3D11DepthStencilState> originalDepth; UINT stencil=0;
        if (!opaqueActorDraw(ctx,frame.color.Get(),frame.depth.Get(),frame.world,viewport,originalDepth,stencil)) return;
        D3D11_DEPTH_STENCIL_DESC depth{};
        if (originalDepth) originalDepth->GetDesc(&depth);
        else { depth.DepthEnable=TRUE; depth.DepthFunc=D3D11_COMPARISON_LESS; }
        ComPtr<ID3D11BlendState> originalBlend; float factor[4]; UINT samples;
        ctx->OMGetBlendState(&originalBlend,factor,&samples);
        if (originalBlend) {
            D3D11_BLEND_DESC blend{}; originalBlend->GetDesc(&blend);
            if (blend.AlphaToCoverageEnable) { rejection="receiver-alpha-coverage"; return; }
            if ((blend.RenderTarget[0].RenderTargetWriteMask&7)!=7) { rejection="receiver-color-write"; return; }
        }
        if (depth.StencilEnable || depth.DepthFunc<D3D11_COMPARISON_NEVER || depth.DepthFunc>D3D11_COMPARISON_ALWAYS) {
            rejection="receiver-depth-state"; return;
        }
        auto &state=readDepth[depth.DepthFunc-1]; depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        if (!state && FAILED(dev->CreateDepthStencilState(&depth,&state))) { rejection="receiver-read-depth"; return; }
        if (!prepare(dev,ctx,frame)) { rejection="delta-target"; return; }
        bool submitted=false;
        for (unsigned i=0;i<pick.count;++i) {
            // Validate and measure this source with the real material, skinning, and cutout.
            const auto original=native && slots?transfer.bind(dev,ctx,native,rows,slots,frame.world,&lights[i],1,constants,NativeLighting::Source::MenuBank,nativeFirst):nullptr;
            if (!original && !matched[i]) continue;
            submitted=true;
            ctx->OMSetDepthStencilState(state.Get(),0);
            ctx->OMSetRenderTargets(1,layers[i].GetAddressOf(),frame.depth.Get());
            if (original) {
                ComPtr<ID3D11Buffer> filtered; UINT offset=0;
                ctx->VSGetConstantBuffers(0,1,&filtered);
                ctx->VSSetConstantBuffers1(0,1,original.GetAddressOf(),&nativeFirst,&constants);
                ctx->OMSetBlendState(nullptr,nullptr,samples); draw.submitNative(ctx);
                ctx->VSSetConstantBuffers1(0,1,filtered.GetAddressOf(),&offset,&constants);
                ctx->OMSetBlendState(subtract.Get(),nullptr,samples); draw.submitNative(ctx);
                ctx->VSSetConstantBuffers1(0,1,original.GetAddressOf(),&nativeFirst,&constants);
                ++matched[i]; ++captures;
            } else {
                ctx->OMSetBlendState(erase.Get(),nullptr,samples); draw.submitNative(ctx);
            }
        }
        if (!submitted) return;
        ctx->OMSetRenderTargets(1,frame.color.GetAddressOf(),frame.depth.Get());
        ctx->OMSetDepthStencilState(originalDepth.Get(),stencil);
        ctx->OMSetBlendState(originalBlend.Get(),factor,samples);
    }

    bool publish(float (&world)[256][4],const ActorCasters &casters,ActorLighting &actor,float strength) {
        if (rejection || !captures || casters.cubeCount!=pick.count || !delta || !compare || !(strength>0)) return false;
        for (unsigned i=0;i<pick.count;++i) {
            std::copy_n(lights[i].position,3,lamps.position[i]);
            lamps.position[i][3]=matched[i]?lights[i].attenuationEnd:0;
        }
        actor.cubes=casters.cubes.Get(); actor.menuPoint=delta.Get();
        world[197][0]=float(dims.SampleDesc.Count); world[197][1]=std::min(strength,1.f); world[197][2]=float(pick.count);
        return true;
    }

    // A later native writer owns its covered samples. Clear the private light
    // contributions using the same rasterization, cutouts, and depth test.
    bool eraseOverwritten(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const MenuFrame &frame,const DrawCall &draw,
                          ID3D11DepthStencilState *originalDepth,const D3D11_DEPTH_STENCIL_DESC &depth,UINT stencil) {
        if (!delta || depth.StencilEnable || depth.DepthFunc<D3D11_COMPARISON_NEVER || depth.DepthFunc>D3D11_COMPARISON_ALWAYS)
            return false;
        ComPtr<ID3D11GeometryShader> geometry;
        ctx->GSGetShader(&geometry,nullptr,nullptr);
        if (geometry) return false;
        ID3D11Buffer *streams[D3D11_SO_BUFFER_SLOT_COUNT]{};
        ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,streams);
        bool extra=false;
        for (auto *buffer:streams) if (buffer) { extra=true; buffer->Release(); }
        ID3D11RenderTargetView *targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,nullptr);
        ID3D11UnorderedAccessView *uavs[D3D11_1_UAV_SLOT_COUNT]{};
        const UINT uavCount=dev->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_1?D3D11_1_UAV_SLOT_COUNT:D3D11_PS_CS_UAV_REGISTER_COUNT;
        ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,uavCount,uavs);
        for (unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i)
            if (targets[i]) { extra|=i!=0; targets[i]->Release(); }
        for (auto *uav:uavs) if (uav) { extra=true; uav->Release(); }
        if (extra) return false;
        auto &read=readDepth[depth.DepthFunc-1];
        if (!read) {
            auto state=depth; state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
            if (FAILED(dev->CreateDepthStencilState(&state,&read))) return false;
        }
        ComPtr<ID3D11BlendState> originalBlend; float factor[4]; UINT samples;
        ctx->OMGetBlendState(&originalBlend,factor,&samples);
        D3D11_BLEND_DESC blend{};
        if (originalBlend) originalBlend->GetDesc(&blend);
        ctx->OMSetDepthStencilState(read.Get(),stencil);
        ctx->OMSetBlendState(blend.AlphaToCoverageEnable?eraseCoverage.Get():erase.Get(),nullptr,samples);
        for (unsigned i=0;i<pick.count;++i) if (matched[i]) {
            ctx->OMSetRenderTargets(1,layers[i].GetAddressOf(),frame.depth.Get());
            draw.submitNative(ctx);
        }
        ctx->OMSetRenderTargets(1,frame.color.GetAddressOf(),frame.depth.Get());
        ctx->OMSetDepthStencilState(originalDepth,stencil);
        ctx->OMSetBlendState(originalBlend.Get(),factor,samples);
        ++erasedDraws;
        return true;
    }
};
}
