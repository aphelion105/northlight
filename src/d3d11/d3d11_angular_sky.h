#pragma once
#include "d3d11_actor.h"
#include "d3d11_sky_outputs.h"
#include "SkyAngularProject.h"
#include "SkyAngularFaces.h"
#include "SkyAngularRadiance.h"
#include "aurora_angular_integrate.h"
#include "aurora_asset_data.h"
#include "aurora_emission.h"
#include "particle_lights.h"
#include "d3d11_flash_reduction.h"

namespace nl11 {
struct AngularSky {
    // The local light cap is fixed at startup. The scene's lamp region can
    // still become resident between the sky draw and the world composite.
    static bool wantsProjection(unsigned family,unsigned lampLimit) {
        return family==1 || (family==2 && lampLimit);
    }
    static constexpr ULONGLONG sourceLifetimeMs=1500;
    struct Cube {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11ShaderResourceView> view;
        UINT size=0;
        bool create(ID3D11Device *dev,UINT n) {
            D3D11_TEXTURE2D_DESC d{};d.Width=d.Height=n;d.ArraySize=6;d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            Cube next;next.size=n;
            if (FAILED(dev->CreateTexture2D(&d,nullptr,&next.texture)) || FAILED(dev->CreateRenderTargetView(next.texture.Get(),nullptr,&next.target)) ||
                FAILED(dev->CreateShaderResourceView(next.texture.Get(),nullptr,&next.view))) return false;
            *this=std::move(next);return true;
        }
    } scratch;
    struct Group {
        ComPtr<ID3D11Buffer> key;
        INT base=0;
        UINT offset=0;
        unsigned family=0;
        std::vector<unsigned> batches;
        Cube image;
        ComPtr<ID3D11Texture2D> staging;
        bool used=false,pending=false,complete=false;
        unsigned captured=0;
        int asset=-1;
        ULONGLONG copied=0,sampled=0;
        std::shared_ptr<const NorthlightAuroraSource::Snapshot> source;
        bool ensureStaging(ID3D11Device *dev) {
            if(staging)return true;
            D3D11_TEXTURE2D_DESC desc{};
            image.texture->GetDesc(&desc);
            desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            return SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging));
        }
    };
    std::vector<Group> groups;
    ComPtr<ID3D11GeometryShader> project,faces;
    ComPtr<ID3D11PixelShader> radiance;
    ComPtr<ID3D11Buffer> camera,emission;
    ComPtr<ID3D11BlendState> unblended;
    NorthlightParticleLights::Frame flashes;
    FlashReduction reduction;
    NorthlightLocalLightSelection::Tracker flashSelection;
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> published;
    std::string map;
    ULONGLONG nextUpdate=0,now=0;
    uint64_t revision=0,selection=1;
    bool begun=false,finished=false,refresh=false;
    bool init(ID3D11Device *dev) {
        wchar_t value[2]{};
        // Diagnostic comparison only. The compact result still has to wait
        // for its producer before CPU lamp selection can see this frame.
        if(GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_FLASH_REDUCTION",value,2)==1 && value[0]==L'1')
            reduction.init(dev);
        D3D11_BUFFER_DESC cb{};cb.ByteWidth=80;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_BLEND_DESC blend{};blend.RenderTarget[0].RenderTargetWriteMask=15;
        if (FAILED(dev->CreateBuffer(&cb,nullptr,&camera))) return false;
        cb.ByteWidth=16;
        return SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&emission)) && SUCCEEDED(dev->CreateBlendState(&blend,&unblended)) &&
            SUCCEEDED(dev->CreateGeometryShader(bytes_SkyAngularProject,sizeof bytes_SkyAngularProject,nullptr,&project)) &&
            SUCCEEDED(dev->CreateGeometryShader(bytes_SkyAngularFaces,sizeof bytes_SkyAngularFaces,nullptr,&faces)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_SkyAngularRadiance,sizeof bytes_SkyAngularRadiance,nullptr,&radiance));
    }
    static std::array<float,3> direction(unsigned face,float u,float v) {
        return NorthlightAuroraAngular::direction(face,u,v);
    }
    template<class Reader>
    static bool readFaces(ID3D11DeviceContext *ctx,Group &group,bool wait,unsigned count,Reader &reader) {
        const UINT n=group.image.size;
        for(unsigned face=0;face<count;++face) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(ctx->Map(group.staging.Get(),face,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped))) return false;
            reader.addFace(face,static_cast<const uint16_t*>(mapped.pData),n,mapped.RowPitch);
            ctx->Unmap(group.staging.Get(),face);
        }
        return true;
    }
    static std::shared_ptr<const NorthlightAuroraSource::Snapshot> snapshot(const NorthlightAuroraSource::Snapshot &value) {
        try {return std::make_shared<NorthlightAuroraSource::Snapshot>(value);}
        catch(const std::bad_alloc &) {return {};}
    }
    bool read(ID3D11DeviceContext *ctx,Group &group,bool wait) {
        if(group.family==2) {
            // Lightning feeds this frame's CPU lamp selection. Face 5 points
            // entirely below the horizon and cannot contain a valid peak.
            NorthlightAuroraAngular::FlashPeak peak;
            if(!readFaces(ctx,group,wait,FlashReduction::Faces,peak))return false;
            flashes.observeSky(peak.sample);return true;
        }
        if(now-group.copied>=sourceLifetimeMs){group.source.reset();return true;}
        NorthlightAuroraAngular::Accumulator acc;
        if(!readFaces(ctx,group,wait,NorthlightAuroraAngular::RadianceGrid::Faces,acc))return false;
        NorthlightAuroraSource::Snapshot value;
        group.source=acc.finalize(selection,revision+1,value)?snapshot(value):nullptr;
        if(group.source){++revision;group.sampled=group.copied;}
        return true;
    }
    void begin(ID3D11DeviceContext *ctx,const char *currentMap) {
        const bool changed=map!=currentMap;
        if(begun&&!changed)return;
        begun=true;finished=false;now=GetTickCount64();
        if(changed) {groups.clear();published.reset();map=currentMap;nextUpdate=0;++selection;flashes.reset();flashSelection.reset();}
        flashes.nextFrame();refresh=now>=nextUpdate;if(refresh)nextUpdate=now+250;
        for(auto &group:groups) {
            if(group.pending && read(ctx,group,false))group.pending=false;
            group.used=group.complete=false;group.captured=0;group.batches.clear();
        }
    }
    void observe(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,const DrawCall &call,unsigned family,unsigned batch,
                 const char *currentMap,const NorthlightAurora::Style &style,const float projection[3],const float inverse[16]) {
        begin(ctx,currentMap);if(finished || !project || (family!=1 && family!=2) || (family==1 && !style.enabled))return;
        ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11DepthStencilView> depth;
        if(!skyDrawTargets(dev,ctx,target,depth))return;
        // Check the current draw even on frames that only reuse an earlier
        // readback. A rejected blend cannot complete an authored batch set.
        ComPtr<ID3D11BlendState> blend;float factors[4];UINT mask;ctx->OMGetBlendState(&blend,factors,&mask);
        D3D11_BLEND_DESC bs{};if(blend)blend->GetDesc(&bs);const auto &rt=bs.RenderTarget[0];
        if(!rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || rt.DestBlend!=D3D11_BLEND_ONE ||
            (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA))return;
        if(family==2 && !flashes.takeDraw(false,true))return;
        ComPtr<ID3D11GeometryShader> oldGS;ctx->GSGetShader(&oldGS,nullptr,nullptr);if(oldGS)return;
        ID3D11Buffer *streams[D3D11_SO_BUFFER_SLOT_COUNT]{};ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,streams);
        bool streaming=false;for(auto *stream:streams)if(stream){stream->Release();streaming=true;}if(streaming)return;
        ComPtr<ID3D11Buffer> vb;UINT stride,offset;ctx->IAGetVertexBuffers(0,1,&vb,&stride,&offset);if(!vb)return;
        auto at=std::find_if(groups.begin(),groups.end(),[&](const Group &g){return g.key==vb && g.family==family && g.base==call.base && g.offset==offset;});
        if(at==groups.end()) {
            if(groups.size()<8) {groups.emplace_back();at=groups.end()-1;}
            else {at=std::find_if(groups.begin(),groups.end(),[](const Group &g){return !g.used && !g.pending;});if(at==groups.end())return;*at={};}
            at->key=vb;at->family=family;at->base=call.base;at->offset=offset;
        }
        auto &group=*at;group.used=true;
        if(family==1 && group.batches.size()<=128)group.batches.push_back(batch);
        if((family==1 && (!refresh || group.pending)) || group.batches.size()>128)return;
        const UINT n=family==1?32:FlashReduction::Size;
        if(scratch.size!=n && !scratch.create(dev,n))return;
        if(!group.image.texture && !group.image.create(dev,n))return;
        if(family==1 && !group.ensureStaging(dev))return;
        D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];UINT viewportCount=16;ctx->RSGetViewports(&viewportCount,viewports);
        ComPtr<ID3D11Buffer> oldCamera;UINT first=0,count=0;ctx->GSGetConstantBuffers1(0,1,&oldCamera,&first,&count);
        float values[20]{};std::copy_n(inverse,16,values);std::copy_n(projection,3,values+16);ctx->UpdateSubresource(camera.Get(),0,nullptr,values,0,0);
        const float clear[4]{};ctx->ClearRenderTargetView(scratch.target.Get(),clear);
        if(!group.captured)ctx->ClearRenderTargetView(group.image.target.Get(),clear);
        D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,scratch.target.GetAddressOf(),nullptr);ctx->OMSetBlendState(unblended.Get(),nullptr,~0u);
        ctx->GSSetConstantBuffers(0,1,camera.GetAddressOf());ctx->GSSetShader(project.Get(),nullptr,0);call.submit(ctx);
        ctx->GSSetShader(nullptr,nullptr,0);ctx->GSSetConstantBuffers1(0,1,oldCamera.GetAddressOf(),&first,&count);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),depth.Get());ctx->OMSetBlendState(blend.Get(),factors,mask);ctx->RSSetViewports(viewportCount,viewports);
        ComPtr<ID3DDeviceContextState> previous;ctx->SwapDeviceContextState(renderer.state.Get(),&previous);ctx->ClearState();
        const auto scale=family==1?NorthlightAuroraSource::emissionScale(style):NorthlightAuroraSource::RGB{};
        float transfer[4]={scale[0],scale[1],scale[2],family==1?style.intensity:1};ctx->UpdateSubresource(emission.Get(),0,nullptr,transfer,0,0);
        ctx->PSSetConstantBuffers(1,1,emission.GetAddressOf());ctx->PSSetShaderResources(0,1,scratch.view.GetAddressOf());
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->GSSetShader(faces.Get(),nullptr,0);ctx->PSSetShader(radiance.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,group.image.target.GetAddressOf(),nullptr);ctx->OMSetBlendState(blend.Get(),factors,~0u);ctx->Draw(3,0);
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);++group.captured;
    }
    static int assetFamily(std::vector<unsigned> &batches) {
        std::sort(batches.begin(),batches.end());
        for(unsigned i=0;i<std::size(NorthlightAuroraNative::AssetFamilies);++i) {
            const auto &family=NorthlightAuroraNative::AssetFamilies[i];
            if(batches.size()==family.count && std::equal(batches.begin(),batches.end(),NorthlightAuroraNative::AssetFamilyBatches+family.offset))return int(i);
        }return -1;
    }
    void resolveFlashes(ID3D11DeviceContext1 *ctx,ID3DDeviceContextState *state,
                        Group *const (&bolts)[FlashReduction::Limit],UINT count) {
        ID3D11ShaderResourceView *inputs[FlashReduction::Limit]{};
        for(UINT i=0;i<count;++i)inputs[i]=bolts[i]->image.view.Get();
        if(reduction.submit(ctx,state,inputs,count)) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if(SUCCEEDED(ctx->Map(reduction.staging.Get(),0,D3D11_MAP_READ,0,&mapped))) {
                const auto *peaks=static_cast<const FlashReduction::Peak*>(mapped.pData);
                for(UINT i=0;i<count;++i)flashes.observeSky(FlashReduction::finish(peaks+i*FlashReduction::Faces));
                ctx->Unmap(reduction.staging.Get(),0);
                return;
            }
        }
        // A CPU fallback still consumes this frame. Issue all copies before
        // the first blocking map so independent groups can progress together.
        ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
        for(UINT i=0;i<count;++i)if(bolts[i]->ensureStaging(device.Get()))
            ctx->CopyResource(bolts[i]->staging.Get(),bolts[i]->image.texture.Get());
        for(UINT i=0;i<count;++i)if(bolts[i]->staging)read(ctx,*bolts[i],true);
    }
    void finish(ID3D11DeviceContext1 *ctx,const float *eye,ID3DDeviceContextState *state=nullptr,bool resolveLightning=true) {
        if(!begun || finished)return;finished=true;
        std::array<unsigned,std::size(NorthlightAuroraNative::AssetFamilies)> seen{};
        // A vertex buffer can carry different authored families over time.
        // Decode the current batch set once, even between scheduled captures.
        for(auto &group:groups)if(group.family==1) {
            const int asset=group.used?assetFamily(group.batches):-1;
            if(asset!=group.asset) {
                group.source.reset();group.pending=false;group.asset=asset;
                if(asset>=0 && !group.captured)nextUpdate=0;
            }
            if(asset>=0)++seen[asset];
        }
        Group *bolts[FlashReduction::Limit]{};
        UINT boltCount=0;
        // A later game draw can have a predicate even though every captured
        // draw was unconditional. It would suppress copies into staging.
        const bool captured=std::any_of(groups.begin(),groups.end(),[resolveLightning](const Group &g){
            return g.captured && (g.family==1 || resolveLightning);
        });
        UnpredicatedCopy copies{captured?ctx:nullptr};
        for(auto &group:groups) {
            if(group.family==1) {
                const bool allDrawn=!refresh || group.pending || group.captured==group.batches.size();
                group.complete=group.asset>=0 && seen[group.asset]==1 && allDrawn;
                if(!group.complete){group.source.reset();group.pending=false;continue;}
            }
            if(!group.captured)continue;
            if(group.family==2) {
                // takeDraw admits at most one group per admitted flash draw.
                if(resolveLightning && boltCount<FlashReduction::Limit)bolts[boltCount++]=&group;
                continue;
            }
            ctx->CopyResource(group.staging.Get(),group.image.texture.Get());
            group.pending=true;group.copied=now;
        }
        if(boltCount)resolveFlashes(ctx,state,bolts,boltCount);
        NorthlightAuroraSource::Snapshot result;
        result.selection=selection;result.revision=14695981039346656037ull;
        for(const auto &group:groups)if(group.family==1 && group.complete && group.source && now-group.sampled<sourceLifetimeMs) {
            result.complete=true;result.revision=(result.revision^group.source->revision)*1099511628211ull;
            for(unsigned i=0;i<result.radiance.size();++i)for(unsigned c=0;c<3;++c)result.radiance[i][c]+=group.source->radiance[i][c];
        }
        published=NorthlightAuroraSource::valid(result)?snapshot(result):nullptr;
        // An empty publication retires the previous flash even if the
        // current region could not consume any lightning.
        flashes.projectSky(nullptr,eye);static const std::vector<NorthlightLocalLights::Light> empty;
        flashes.publish(nullptr,0,empty,eye,flashSelection);
    }
    void nextFrame() {begun=finished=false;published.reset();flashes.outputCount=0;}
};
}
