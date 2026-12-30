#pragma once
#include "hdr_windows_display.h"
#include "hdr_pipeline.h"
#include "HdrMeter.h"
#include "HdrReduceLinear.h"
#include "HdrAdapt.h"
#include "HdrDecodeWorld.h"
#include "HdrBloomHorizontal.h"
#include "HdrBloomVertical.h"
#include "HdrBloomWideHorizontal.h"
#include "HdrBloomWideVertical.h"
#include "HdrBloomWideResolve.h"
#include "HdrWorldForUI.h"
#include "HdrDisplay.h"
#include "Hdr10Output.h"
#include "HdrCopy.h"
#include "d3d11_hud.h"
#include "d3d11_hdr_emission.h"

namespace nl11 {
inline bool advancedOutput(HWND window,float &peak) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    return NorthlightHdrDisplay::advancedOutput(factory.Get(),window,peak);
}
// The client caches OM bindings across its original blt-model Present.
// Flip presentation unbinds the back buffer. Restore that exact view only
// when the rest of the application state still matches the captured pass.
struct HdrFlipBinding {
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    void remember(ID3D11DeviceContext *ctx,ID3D11Resource *back) {
        color.Reset(); depth.Reset();
        ID3D11RenderTargetView *targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ctx->OMGetRenderTargets(UINT(std::size(targets)),targets,&depth);
        bool single=targets[0]!=nullptr;
        for (size_t i=1;i<std::size(targets);++i) if (targets[i]) {
            single=false;
            targets[i]->Release();
        }
        ComPtr<ID3D11Resource> bound;
        if (single) targets[0]->GetResource(&bound);
        if (back && bound.Get()==back) color.Attach(targets[0]);
        else {
            if (targets[0]) targets[0]->Release();
            depth.Reset();
        }
    }
    bool restore(ID3D11DeviceContext *ctx,ID3D11Resource *back) {
        if (!color) return false;
        auto view=std::move(color);
        auto previousDepth=std::move(depth);
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        if (resource.Get()!=back) return false;
        ComPtr<ID3D11RenderTargetView> now;
        ComPtr<ID3D11DepthStencilView> dsv;
        ctx->OMGetRenderTargets(1,&now,&dsv);
        if (now || dsv!=previousDepth) return false;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,view.GetAddressOf(),dsv.Get(),1,
            D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
        return true;
    }
};

struct Hdr {
    HdrFlipBinding flip;
    HdrHud hud;
    WorldEmission emission;
    using Values=std::array<float,NorthlightHdrSettingsContract::Count>;
    Values settings=NorthlightHdrSettingsContract::defaults();
    float peak=0;
    Pass meter,reduce,adapt,decode,horizontal,vertical,world,display;
    Pass wideHorizontal,wideVertical,wideResolve;
    Pass nativeCopy,encodePq;
    // The game blends extended, encoded RGB all the way through the UI.
    // Quantize only once at presentation, never in the client's render passes.
    Texture canvas;
    bool hdr10() const { return canvas.rtv!=nullptr; }
    bool prepareHdr10(ID3D11Device *d,UINT w,UINT h) {
        constexpr auto fp=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Texture next;
        if (!encodePq.create(d,bytes_Hdr10Output) || !next.create(d,w,h,fp,fp,{1,0},true) || !prepare(d,w,h)) return false;
        canvas=std::move(next);
        return true;
    }
    ID3D11Resource *scene(ID3D11Resource *back) const {
        return hdr10()?canvas.texture.Get():back;
    }
    bool redirect(ID3D11DeviceContext *ctx,ID3D11Resource *back,ID3D11RenderTargetView *bound,ID3D11DepthStencilView *depth) const {
        if (!hdr10() || !bound || !back) return false;
        ComPtr<ID3D11Resource> target; bound->GetResource(&target);
        if (target.Get()!=back) return false;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,canvas.rtv.GetAddressOf(),depth,1,
            D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
        return true;
    }
    Texture converted;
    DXGI_FORMAT convertedFormat=DXGI_FORMAT_UNKNOWN;
    Texture wide[3];
    Texture snapshot,linear,meter64,meter8,stats,history[2],bloom[2];
    UINT width=0,height=0,index=0;
    ULONGLONG updated=0;
    bool meteredThisFrame=false,reportedWorld=false;
    NorthlightHdrPipeline::CameraHistory exposureCamera;
    void load(const std::filesystem::path &root) {
        using namespace NorthlightHdrSettingsContract;
        const auto ini=root/L"northlight-renderer.ini";
        for (unsigned i=0;i<Count;++i) {
            std::string name=Keys[i].name; std::wstring key(name.begin(),name.end()); wchar_t value[64]{};
            GetPrivateProfileStringW(L"Renderer",key.c_str(),L"",value,64,ini.c_str());
            char text[256]{};
            WideCharToMultiByte(CP_UTF8,0,value,-1,text,sizeof text,nullptr,nullptr);
            settings[i]=read(Keys[i],text);
        }
    }
    bool init(ID3D11Device *d) {
        emission.init(d);
        return hud.init(d) && nativeCopy.create(d,bytes_HdrCopy) && meter.create(d,bytes_HdrMeter) && reduce.create(d,bytes_HdrReduceLinear) &&
            adapt.create(d,bytes_HdrAdapt) && decode.create(d,bytes_HdrDecodeWorld) &&
            horizontal.create(d,bytes_HdrBloomHorizontal) && vertical.create(d,bytes_HdrBloomVertical) &&
            wideHorizontal.create(d,bytes_HdrBloomWideHorizontal) && wideVertical.create(d,bytes_HdrBloomWideVertical) &&
            wideResolve.create(d,bytes_HdrBloomWideResolve) &&
            world.create(d,bytes_HdrWorldForUI) && display.create(d,bytes_HdrDisplay);
    }
    bool prepare(ID3D11Device *d,UINT w,UINT h) {
        if (width==w && height==h) return true;
        auto create=[&](Texture &target,UINT tw,UINT th,bool output=true) {
            Texture next;
            if (!next.create(d,tw,th,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},output)) return false;
            target=std::move(next); return true;
        };
        width=height=0; updated=0; converted={}; convertedFormat=DXGI_FORMAT_UNKNOWN;
        for (auto &t:wide) t={};
        using namespace NorthlightHdrPipeline;
        if (!create(snapshot,w,h,false) || !create(linear,w,h) || !create(meter64,MeterSide,MeterSide) ||
            !create(meter8,ReduceSide,ReduceSide) ||
            !create(stats,1,1) || !create(history[0],1,1) || !create(history[1],1,1)) return false;
        const auto [bw,bh]=NorthlightBloom::Layout::compact(w,h);
        for (auto &t:bloom) if (!create(t,bw,bh)) return false;
        width=w; height=h; return true;
    }
    // TexCopy uses the original 8-bit swap-chain format when copying a rectangle
    // into the client's screen texture. D3D11 raw copies cannot convert FP16.
    bool copyLegacy(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11Texture2D *source,
                    ID3D11Texture2D *dest,UINT sub,const D3D11_BOX *box,UINT x,UINT y) {
        D3D11_TEXTURE2D_DESC src{},dst{}; source->GetDesc(&src); dest->GetDesc(&dst);
        DXGI_FORMAT output;
        switch (dst.Format) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            output=DXGI_FORMAT_R8G8B8A8_UNORM; break;
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            output=DXGI_FORMAT_B8G8R8A8_UNORM; break;
        case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
            output=DXGI_FORMAT_B8G8R8X8_UNORM; break;
        default: return false;
        }
        if (src.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || src.SampleDesc.Count!=1 || dst.SampleDesc.Count!=1 ||
            sub>=dst.MipLevels*dst.ArraySize || !prepare(dev,src.Width,src.Height)) return false;
        FamilyPass timing(renderer.costs.get(),CostFamily::Hdr,"Legacy scene copy");
        if (convertedFormat!=output) {
            Texture next;
            if (!next.create(dev,width,height,output,output,{1,0},true)) return false;
            converted=std::move(next); convertedFormat=output;
        }
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        ctx->CopyResource(snapshot.texture.Get(),source);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        nativeCopy.draw(ctx,converted.rtv.Get(),width,height,snapshot.srv.Get(),nullptr,nullptr);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopySubresourceRegion(dest,sub,x,y,0,converted.texture.Get(),0,box);
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
    bool process(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *target,
                 bool beforeUI,ID3D11ShaderResourceView *depth=nullptr,const float *depthRange=nullptr,
                 NorthlightHdrPipeline::View view={}) {
        using namespace NorthlightHdrPipeline;
        using namespace NorthlightHdrSettingsContract;
        ComPtr<ID3D11Resource> res; ComPtr<ID3D11Texture2D> tex;
        target->GetResource(&res); if (FAILED(res.As(&tex))) return false;
        D3D11_TEXTURE2D_DESC desc{}; tex->GetDesc(&desc);
        const bool pq=!beforeUI && hdr10();
        if (desc.Format!=(pq?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT) ||
            !prepare(dev,desc.Width,desc.Height)) return false;
        FamilyPass timing(renderer.costs.get(),CostFamily::Hdr,beforeUI?"HDR world snapshot":pq?"HDR10 presentation":"scRGB presentation");
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (!pq) {
            if (desc.SampleDesc.Count>1) ctx->ResolveSubresource(snapshot.texture.Get(),0,tex.Get(),0,desc.Format);
            else ctx->CopyResource(snapshot.texture.Get(),tex.Get());
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[]={renderer.linear.Get(),renderer.linear.Get(),renderer.linear.Get()};
        ctx->PSSetSamplers(0,3,samplers);
        float c[256][4]{};
        auto upload=[&]{ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);};
        const auto output=outputNits(settings,peak);
        auto uploadUi=[&]{
            // c7 holds texel size during world decode and UI white at both UI boundaries.
            uiRow(c[7],scRgb(output.uiWhite));
            upload();
        };
        if (beforeUI) {
            const Controls controls(settings);
            auto measure=[&](ID3D11ShaderResourceView *scene,bool encoded) {
                timing.next(CostFamily::Hdr,encoded?"Legacy highlight meter":"Exposure meter");
                Texture* targets[]={&meter64,&meter8,&stats};
                meterScene(c[2],encoded,[&](unsigned stage,unsigned side){
                    upload();
                    (stage?reduce:meter).draw(ctx,targets[stage]->rtv.Get(),side,side,scene,nullptr,nullptr);
                    scene=targets[stage]->srv.Get();
                    return true;
                });
            };
            // Only legacy highlight recovery needs encoded-scene statistics.
            if (controls.legacyExpansion>0) measure(snapshot.srv.Get(),true);
            timing.next(CostFamily::Hdr,"World decode and expansion");
            decodeRows(c[2],c[7],controls.legacyExpansion,width,height,depthRange?depthRange[0]:0,depthRange?depthRange[1]:1,false,depth!=nullptr);
            upload(); decode.draw(ctx,linear.rtv.Get(),width,height,snapshot.srv.Get(),depth,stats.srv.Get());
            const bool metered=controls.meterWorld(view.valid());
            if (metered) {
                const auto now=GetTickCount64();
                measure(linear.srv.Get(),false);
                timing.next(CostFamily::Hdr,"Exposure adaptation");
                const bool ready=adaptation(controls,float(now-updated)*.001f,view.reference,updated!=0,exposureCamera.cut(view),c[3],c[4]);
                upload(); adapt.draw(ctx,history[index^1].rtv.Get(),1,1,stats.srv.Get(),ready?history[index].srv.Get():stats.srv.Get(),nullptr);
                index^=1; updated=now; exposureCamera.accept(view);
            } else updated=0;
            meteredThisFrame=metered;
            ID3D11ShaderResourceView *bloomView=nullptr;
            NorthlightBloom::Layout halo;
            if (NorthlightBloom::useWide(controls.bloom,controls.wideBloom)) {
                const auto layout=NorthlightBloom::Layout::reduced(width,height);
                const auto [sw,sh]=layout;
                if (!wide[2].srv) {
                    Texture next[3]; bool ready=true;
                    for (int i=0;i<3 && ready;++i)
                        ready=next[i].create(dev,sw,i?sh:height,desc.Format,desc.Format,{1,0},true);
                    if (ready) std::move(std::begin(next),std::end(next),std::begin(wide));
                }
                if (wide[2].srv) {
                    timing.next(CostFamily::Hdr,"Wide HDR bloom");
                    layout.reduction(c[2],width,height);
                    upload(); wideHorizontal.draw(ctx,wide[0].rtv.Get(),sw,height,linear.srv.Get(),nullptr,nullptr);
                    wideVertical.draw(ctx,wide[1].rtv.Get(),sw,sh,wide[0].srv.Get(),nullptr,nullptr);
                    layout.resolve(c[2]); upload();
                    wideResolve.draw(ctx,wide[2].rtv.Get(),sw,sh,wide[1].srv.Get(),nullptr,nullptr);
                    bloomView=wide[2].srv.Get();
                    halo=layout;
                }
            }
            if (controls.bloom>0 && !bloomView) {
                timing.next(CostFamily::Hdr,"HDR bloom");
                const auto compact=NorthlightBloom::Layout::compact(width,height);
                const auto [bw,bh]=compact;
                compact.horizontal(c[2],width,controls.deband); upload();
                horizontal.draw(ctx,bloom[0].rtv.Get(),bw,bh,linear.srv.Get(),nullptr,nullptr);
                compact.vertical(c[2],controls.deband); upload();
                vertical.draw(ctx,bloom[1].rtv.Get(),bw,bh,bloom[0].srv.Get(),nullptr,nullptr);
                bloomView=bloom[1].srv.Get();
            }
            timing.next(CostFamily::Hdr,"Tone mapping and UI transfer");
            presentation(controls,output,metered,bloomView!=nullptr,halo,width,height,c);
            const bool msaa=desc.SampleDesc.Count>1 && renderer.targets.processed.rtv;
            if (msaa) ctx->CopyResource(renderer.targets.originalSamples.texture.Get(),tex.Get());
            uploadUi(); world.draw(ctx,msaa?renderer.targets.processed.rtv.Get():target,width,height,linear.srv.Get(),history[index].srv.Get(),bloomView);
            if (msaa) {
                ctx->OMSetRenderTargets(1,&target,nullptr);
                ID3D11ShaderResourceView *src[]={renderer.targets.originalSamples.srv.Get(),renderer.targets.processed.srv.Get()};
                ctx->PSSetShaderResources(1,2,src); ctx->PSSetShader(renderer.msColor.Get(),nullptr,0); ctx->Draw(3,0);
            }
        } else {
            // Some menus reach Present without a world or backdrop pass.
            if (!meteredThisFrame) updated=0;
            meteredThisFrame=false;
            uploadUi();
            if (pq) {
                display.draw(ctx,linear.rtv.Get(),width,height,canvas.srv.Get(),nullptr,nullptr);
                encodePq.draw(ctx,target,width,height,linear.srv.Get(),nullptr,nullptr);
            } else display.draw(ctx,target,width,height,snapshot.srv.Get(),nullptr,nullptr);
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
