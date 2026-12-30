#pragma once
#include "d3d11_water.h"
#include "TideglassPuddles.h"
#include "../water/tideglass_ground_wetness.h"

namespace nl11 {
struct GroundPuddles {
    WaterGround ground;
    WaterProgram program;
    ULONGLONG updated=0;
    NorthlightTideglass::GroundWetness wetness;
    bool attempted=false;

    bool advance(const Config &cfg,const NorthlightWeather::State &weather,ULONGLONG now,std::string_view map) {
        const float rain=cfg.testRain>=0?cfg.testRain:weather.kind==NorthlightWeather::Kind::Rain?weather.intensity:0.f;
        updated=now;
        wetness.advance(map,now,rain,cfg.puddleFillSeconds,cfg.puddleDrySeconds);
        return cfg.enable && cfg.puddles>0 && wetness.value()>0;
    }

    bool draw(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact,Water &water,
              ID3D11RenderTargetView *color,ID3D11DepthStencilView *depth,const float (*world)[4],
              const NorthlightWmoContext::Lighting &sky,const float (*skyPalette)[3],float lightTransmission,
              const std::shared_ptr<const NorthlightGI::BVH> &terrain,bool waterFollows=false) {
        if (!attempted) {attempted=true;program.init(dev,bytes_TideglassPuddles);}
        if (!program.shader) return false;
        FamilyPass timing(contact.costs.get(),CostFamily::Tideglass,"Terrain puddles");
        float c[256][4]{};
        if (!ground.update(dev,ctx,water.map,world[6],water.liquids.window,terrain,c,false,true)) return false;
        ComPtr<ID3D11Resource> colorResource,depthResource;
        color->GetResource(&colorResource);depth->GetResource(&depthResource);
        ComPtr<ID3D11Texture2D> ct,dt;
        if (FAILED(colorResource.As(&ct)) || FAILED(depthResource.As(&dt))) return false;
        D3D11_TEXTURE2D_DESC cd{},zd{};ct->GetDesc(&cd);dt->GetDesc(&zd);
        D3D11_RENDER_TARGET_VIEW_DESC view{};color->GetDesc(&view);
        auto &targets=contact.targets;
        if (!targets.prepare(dev,cd,view.Format,zd)) return false;

        const auto &cfg=water.settings.Get();
        const float nearZ=world[0][2],farZ=world[0][3],span=1/world[2][0],minZ=world[1][3];
        c[0][2]=float(cd.Width);c[0][3]=float(cd.Height);
        std::copy_n(world[0],2,c[1]);std::copy_n(world[1],2,c[2]);
        c[3][0]=minZ+span*farZ/(farZ-nearZ);c[3][1]=-nearZ*span*farZ/(farZ-nearZ);c[3][2]=minZ+span;c[3][3]=1;
        std::memcpy(c[4],world[3],64);
        c[8][3]=1;
        for (unsigned i=0;i<3;++i) for (unsigned j=0;j<3;++j) {
            c[16+i][j]=world[3+j][i];c[19][j]-=world[6][i]*c[16+i][j];
        }
        c[19][3]=1;
        c[9][0]=cfg.testSeconds>=0?cfg.testSeconds:float((updated-water.startedAt)%3600000)*.001f;
        const auto light=water.directionalLight(sky,lightTransmission);
        std::copy_n(light.direction,3,c[11]);c[11][3]=light.visibility;
        std::copy_n(world[26],3,c[14]);c[15][2]=1;
        std::copy_n(light.colour,3,c[20]);c[21][3]=farZ;
        c[42][0]=wetness.value();c[42][1]=wetness.rain();c[42][2]=cfg.puddles;c[42][3]=cfg.rainRingStrength;
        std::copy_n(c[26],3,c[43]);c[43][3]=GroundMap::kCellSize;
        // Keep the puddle grid in c43. A camera move can put the fine shore grid at a different origin.
        const bool shore=waterFollows && water.wantsShore() && water.shoreline.matches(color,depth) &&
            water.ground.field.coversShore(WaterGround::Field::keyAt(water.map,world[6],water.liquids.window,terrain));
        if (shore) {
            NorthlightTideglass::groundFieldRows(c,water.ground.origin);
            water.shoreline.seconds=c[9][0];
            c[9][1]=ConfigFile::WaterStyle(cfg).waveStrength;
        }
        const bool regional=shore && water.regionalStyle && water.styles.bind(dev,ctx,water.liquids.window,c);
        auto *skyMemory=water.skyRead>=0?water.skyHistory[water.skyRead].srv.Get():nullptr;
        c[45][3]=skyMemory?0.f:-1.f;
        if (cfg.waterAtmosphere && skyPalette) {
            c[45][0]=2;
            for (unsigned i=0;i<6;++i) std::copy_n(skyPalette[i],3,c[82+i]);
        }

        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(contact.state.Get(),&previous);ctx->ClearState();
        ctx->CopyResource(targets.depth.texture.Get(),dt.Get());
        const bool ms=cd.SampleDesc.Count>1;
        const D3D11_VIEWPORT viewport{0,0,float(cd.Width),float(cd.Height),0,1};
        ctx->RSSetViewports(1,&viewport);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(contact.vs.Get(),nullptr,0);
        auto *z=targets.depth.srv.Get();
        if (ms) {
            ctx->CopyResource(targets.originalSamples.texture.Get(),ct.Get());
            ctx->ResolveSubresource(targets.scene.texture.Get(),0,ct.Get(),0,view.Format);
            ctx->OMSetRenderTargets(1,targets.resolved.rtv.GetAddressOf(),nullptr);
            ctx->PSSetShaderResources(0,1,&z);ctx->PSSetShader(contact.msDepth.Get(),nullptr,0);ctx->Draw(3,0);
            z=targets.resolved.srv.Get();
        } else ctx->CopyResource(targets.scene.texture.Get(),ct.Get());
        ID3D11ShaderResourceView *inputs[29]={z,z,targets.scene.srv.Get()};
        inputs[5]=skyMemory;inputs[7]=ground.bed.srv.Get();
        if (water.splashes.draw(dev,ctx,contact,c,updated*.001,cfg.rainRings,inputs[7],nullptr))
            inputs[9]=water.splashes.rings.srv.Get();
        ctx->RSSetViewports(1,&viewport);
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
        ID3D11SamplerState *point[]={contact.point.Get(),contact.point.Get()};
        ctx->PSSetSamplers(0,2,point);
        for (UINT slot:{2u,7u,9u}) ctx->PSSetSamplers(slot,1,contact.linear.GetAddressOf());
        auto *output=ms?targets.processed.rtv.Get():color;
        ctx->OMSetRenderTargets(1,&output,nullptr);ctx->OMSetBlendState(water.rgb.Get(),nullptr,~0u);
        if (shore) {
            inputs[6]=water.ground.bed.srv.Get();inputs[8]=water.ground.shore.srv.Get();
            if (regional) inputs[28]=water.styles.regions.srv.Get();
            for (UINT slot:{6u,8u}) ctx->PSSetSamplers(slot,1,contact.linear.GetAddressOf());
        }
        (shore?water.shoreline.puddles:program).bind(ctx,inputs);ctx->Draw(3,0);
        if (ms) {
            ctx->OMSetRenderTargets(1,&color,nullptr);
            ID3D11ShaderResourceView *samples[]={targets.originalSamples.srv.Get(),targets.processed.srv.Get()};
            ctx->PSSetShaderResources(1,2,samples);ctx->PSSetShader(contact.msColor.Get(),nullptr,0);ctx->Draw(3,0);
        }
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
        return true;
    }
};
}
