#pragma once
#include "MenuSky.h"
#include "d3d11_contact.h"
#include "world_math.h"
#include "d3d11_actor.h"
#include "d3d11_menu_scene.h"
#include "d3d11_menu_point_shadow.h"
#include "menu_environment.h"
#include <set>

namespace nl11 {
// Every input refers to the same admitted menu target pair and expires with it.
struct MenuLighting {
    struct Inputs {
        ID3D11ShaderResourceView *nearMap=nullptr,*farMap=nullptr,*field=nullptr;
        const LampConstants *lamps=nullptr;
        ID3D11SamplerState *pointCompare=nullptr;
        ActorLighting actor;
        bool authored=false;
    };

    ActorCasters casters;
    ComPtr<ID3D11ShaderResourceView> neutralField;
    ComPtr<ID3D11PixelShader> sky;
    ComPtr<ID3D11DepthStencilState> clearSamples;
    ComPtr<ID3D11BlendState> rgb;
    std::unique_ptr<MenuPointShadow> point;
    bool shadows=false;
    bool pointDiagnostics=false;
    std::set<std::pair<std::string,std::string>> pointReports;
    std::string diagnosticQueryScene;

    bool init(ID3D11Device1 *device,bool enableShadows,bool enableFog,bool enableSky,bool enablePoints=false,bool diagnostics=false) {
        pointDiagnostics=enablePoints && diagnostics;
        const bool ready=(enableShadows || enablePoints) && casters.init(device,false,enablePoints,enableShadows);
        shadows=enableShadows && ready;
        casters.radius=0; // Menu actors and backdrop geometry share this local shadow map.
        if (ready && enablePoints && casters.pointProject) {
            auto next=std::make_unique<MenuPointShadow>();
            if (next->init(device)) point=std::move(next);
        }
        if (enableFog) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=desc.Height=desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Usage=D3D11_USAGE_IMMUTABLE; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            const float neutral[4]{};
            const D3D11_SUBRESOURCE_DATA data{neutral,sizeof neutral,0};
            ComPtr<ID3D11Texture2D> texture;
            if (SUCCEEDED(device->CreateTexture2D(&desc,&data,&texture)))
                device->CreateShaderResourceView(texture.Get(),nullptr,&neutralField);
        }
        if (enableSky) {
            D3D11_DEPTH_STENCIL_DESC depth{};
            depth.DepthEnable=TRUE; depth.DepthFunc=D3D11_COMPARISON_EQUAL;
            D3D11_BLEND_DESC blend{};
            blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED |
                D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
            if (FAILED(device->CreateDepthStencilState(&depth,&clearSamples)) ||
                FAILED(device->CreateBlendState(&blend,&rgb)) ||
                FAILED(device->CreatePixelShader(bytes_MenuSky,sizeof bytes_MenuSky,nullptr,&sky))) sky.Reset();
        }
        return shadows || point || neutralField || sky;
    }

    bool capture(ID3D11DeviceContext1 *ctx,MenuFrame &frame,const DrawCall &draw,bool first) {
        if (!shadows || !frame.lit) return false;
        return casters.capture(ctx,frame.color.Get(),frame.depth.Get(),draw,frame.world,
            frame.key.c_str(),frame.light.lightDirection,nullptr,{},first);
    }

    void unprovenReceiver(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const MenuFrame &frame,
                          const DrawCall &draw,bool replayable) {
        if (!point || !point->captures || point->rejection || !draw.count || !draw.instances) return;
        ComPtr<ID3D11RenderTargetView> color; ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(1,&color,&depth);
        if (color!=frame.color || depth!=frame.depth) return;
        ComPtr<ID3D11DepthStencilState> state; UINT stencil=0;
        ctx->OMGetDepthStencilState(&state,&stencil);
        D3D11_DEPTH_STENCIL_DESC desc{};
        if (state) state->GetDesc(&desc);
        else { desc.DepthEnable=TRUE; desc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL; desc.DepthFunc=D3D11_COMPARISON_LESS; }
        if (!desc.DepthEnable || desc.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ZERO) return;
        if (!replayable || !point->eraseOverwritten(dev,ctx,frame,draw,state.Get(),desc,stencil))
            point->rejection="receiver-overwrite";
    }

    template<class Rows> bool capture(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,MenuFrame &frame,const DrawCall &draw,
                                      bool first,ID3D11Buffer *native,const Rows &rows,unsigned slots,UINT constants,UINT nativeFirst=0) {
        if (!point) return capture(ctx,frame,draw,first);
        if (!frame.lit) return false;
        if (first) point->begin(ctx,frame);
        point->observe(frame,rows.c[17],slots,first);
        if (!casters.capture(ctx,frame.color.Get(),frame.depth.Get(),draw,frame.world,frame.key.c_str(),
                             frame.light.lightDirection,point->lights.data(),point->pick,first)) {
            unprovenReceiver(dev,ctx,frame,draw,true);
            return false;
        }
        if (casters.cubeCount) point->record(dev,ctx,frame,draw,native,rows,slots,constants,nativeFirst);
        return true;
    }

    static NorthlightMenu::Environment environment(const MenuFrame &frame) {
        return NorthlightMenu::environment(frame.key.c_str(),frame.light.ambient,frame.light.direct);
    }

    bool seedSky(ID3D11DeviceContext1 *ctx,Contact &contact,const MenuFrame &frame) const {
        if (!sky || frame.mood==NorthlightMenu::Mood::Unknown || !NorthlightMenu::wantsSkyPalette(frame.key) || !frame.color || !frame.depth) return false;
        ComPtr<ID3D11DepthStencilView> depth;
        ComPtr<ID3D11RenderTargetView> color;
        ctx->OMGetRenderTargets(1,&color,&depth);
        if (color!=frame.color || depth!=frame.depth) return false;
        auto backdrop=environment(frame);
        float c[256][4]{};
        c[0][0]=frame.world[0][0]; c[0][1]=frame.world[0][1];
        std::copy_n(frame.world[1],3,c[1]);
        std::memcpy(c[2],frame.world[3],64);
        for (unsigned i=0;i<6;++i) std::copy_n(backdrop.atmosphere.sky.color[i],3,c[51+i]);

        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(contact.state.Get(),&previous); ctx->ClearState();
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,c,0,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(contact.vs.Get(),nullptr,0);
        ctx->PSSetShader(sky.Get(),nullptr,0); ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
        ctx->OMSetRenderTargets(1,frame.color.GetAddressOf(),frame.depth.Get());
        ctx->OMSetDepthStencilState(clearSamples.Get(),0); ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
        // The fullscreen vertex depth of zero maps to one. The DSV tests each MSAA sample.
        D3D11_VIEWPORT viewport{0,0,float(frame.camera.width),float(frame.camera.height),1,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->Draw(3,0);
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr);
        return true;
    }

    Inputs prepare(ID3D11DeviceContext1 *,Contact &,MenuFrame &frame,bool hasCasters,float shadowStrength) {
        Inputs result;
        auto &c=frame.world;
        std::copy_n(frame.light.lightDirection,3,c[16]);
        std::copy_n(frame.light.direct,3,c[17]); std::copy_n(frame.light.ambient,3,c[18]);
        if (shadows && hasCasters && frame.lit && shadowStrength>0) {
            using NorthlightGI::Vec3;
            const Vec3 eye{c[6][0],c[6][1],c[6][2]},direction{c[16][0],c[16][1],c[16][2]};
            const float radius=NorthlightShadowCascades::NearRadius;
            NorthlightWorldMath::shadowMatrix(eye,direction,radius,c[7]);
            std::memcpy(c[11],c[7],64);
            c[17][3]=1;
            c[2][1]=c[2][2]=radius; c[2][3]=1.f/1024;
            c[20][2]=std::min(shadowStrength,1.f);
            c[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;
            c[35][0]=NorthlightWorldMath::InverseShadowDepth;
            result.nearMap=result.farMap=casters.nearMap.view.Get();
        }
        if (point && hasCasters && frame.lit && point->publish(c,casters,result.actor)) {
            result.lamps=&point->lamps;
            result.pointCompare=point->compare.Get();
        }
        if (neutralField && frame.mood!=NorthlightMenu::Mood::Unknown) {
            const auto backdrop=environment(frame);
            float fog[38][4];
            NorthlightMenu::fogRows(backdrop.atmosphere,frame.camera.farZ,c[6][2],fog);
            std::memcpy(c[116],fog,sizeof fog);
            c[21][0]=2;
            c[27][0]=1;
            // A menu has no regional terrain atlas. The authored march uses its unmasked outside-atlas fallback.
            c[31][0]=c[31][1]=1e7f; c[31][2]=1;
            result.field=neutralField.Get(); result.authored=true;
        }
        return result;
    }

    std::string diagnosePoints(ID3D11DeviceContext1 *ctx,const Contact &contact,const MenuFrame &frame,
                               const Inputs &inputs,bool verified) {
        if (!pointDiagnostics) return {};
        const auto key=frame.key.empty()?"unidentified":frame.key.c_str();
        const bool current=point && point->scene==frame.key;
        const auto *state=current?point.get():nullptr;
        const char *reason=nullptr;
        UINT64 samples=0;
        if (!verified || !frame.depth) reason="target-proof";
        else if (frame.key.empty()) reason="backdrop-identity";
        else if (!point) reason="point-resources";
        else if (!frame.lit) reason="native-lighting";
        else if (!frame.casterDraws || !current) reason="caster-admission";
        else if (state->rejection) reason=state->rejection;
        else if (!state->pick.count) reason=state->bankDraws?"no-decoded-sources":"no-native-bank";
        else if (casters.cubeCount!=state->pick.count) reason="cube-count";
        else if (!state->captures) reason="no-matched-replays";
        else if (!inputs.lamps) reason="publication";
        else if (diagnosticQueryScene!=frame.key) diagnosticQueryScene=frame.key;
        else if (contact.menuPointSamples) { samples=contact.menuPointSamples; reason="visible"; }
        else if (contact.menuPointPending && ctx->GetData(contact.menuPointQuery.Get(),&samples,sizeof samples,
                                                        D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
            reason=samples?"visible":"zero-visible-samples";
        if (!reason || !pointReports.emplace(key,reason).second) return {};

        const std::array<unsigned,4> matched=state?state->matched:std::array<unsigned,4>{};
        char report[384];
        std::snprintf(report,sizeof report,
            "Northlight D3D11 menu point diagnostic scene=%s reason=%s lit=%u casters=%u bankDraws=%u bankSlots=%u decoded=%u selected=%u cubes=%u captures=%u matched=%u/%u/%u/%u erasedDraws=%u pixels=%llu",
            key,reason,unsigned(frame.lit),frame.casterDraws,state?state->bankDraws:0,state?state->bankSlots:0,
            state?state->recentCount:0,state?state->pick.count:0,current?casters.cubeCount:0,state?state->captures:0,
            matched[0],matched[1],matched[2],matched[3],state?state->erasedDraws:0,static_cast<unsigned long long>(samples));
        return report;
    }
};
}
