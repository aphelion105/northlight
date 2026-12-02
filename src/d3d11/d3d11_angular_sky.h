#pragma once
#include "d3d11_actor.h"
#include "SkyAngularProject.h"
#include "SkyAngularFaces.h"
#include "SkyAngularRadiance.h"
#include "aurora_asset_data.h"
#include "aurora_emission.h"
#include "particle_lights.h"
#include <DirectXPackedVector.h>

namespace nl11 {
struct AngularSky {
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
        bool used=false,captured=false,pending=false,complete=false;
        ULONGLONG sampled=0;
        std::shared_ptr<const NorthlightAuroraSource::Snapshot> source;
    };
    std::vector<Group> groups;
    ComPtr<ID3D11GeometryShader> project,faces;
    ComPtr<ID3D11PixelShader> radiance;
    ComPtr<ID3D11Buffer> camera,emission;
    ComPtr<ID3D11BlendState> unblended;
    NorthlightParticleLights::Frame flashes;
    NorthlightLocalLightSelection::Tracker flashSelection;
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> published;
    std::string map;
    ULONGLONG nextUpdate=0,now=0;
    uint64_t revision=0,selection=1;
    bool begun=false,finished=false,refresh=false;
    bool init(ID3D11Device *dev) {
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
        std::array<float,3> d=face==0?std::array<float,3>{1,v,-u}:face==1?std::array<float,3>{-1,v,u}:
            face==2?std::array<float,3>{u,1,-v}:face==3?std::array<float,3>{u,-1,v}:
            face==4?std::array<float,3>{u,v,1}:std::array<float,3>{-u,v,-1};
        const float inv=1/std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);for(auto &c:d)c*=inv;return d;
    }
    bool read(ID3D11DeviceContext *ctx,Group &group,bool wait) {
        auto value=std::make_shared<NorthlightAuroraSource::Snapshot>();
        double weights[NorthlightAuroraSource::SectorCount]{};
        NorthlightParticleLights::Sample flash;
        const UINT n=group.image.size;
        for(unsigned face=0;face<6;++face) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(ctx->Map(group.staging.Get(),face,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped))) return false;
            for(UINT y=0;y<n;++y) for(UINT x=0;x<n;++x) {
                const float u=2*(x+.5f)/n-1,v=1-2*(y+.5f)/n;
                const auto d=direction(face,u,v);const int sector=NorthlightAuroraSource::sector(d[0],d[1],d[2]);
                if(sector<0)continue;
                const auto *pixel=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(mapped.pData)+y*mapped.RowPitch)+x*4;
                float rgb[3];for(unsigned c=0;c<3;++c)rgb[c]=std::max(0.f,DirectX::PackedVector::XMConvertHalfToFloat(pixel[c]));
                const float weight=std::pow(1+u*u+v*v,-1.5f);weights[sector]+=weight;
                for(unsigned c=0;c<3;++c)value->radiance[sector][c]+=rgb[c]*weight;
                const float peak=std::max({rgb[0],rgb[1],rgb[2]});
                if(peak>flash.brightest) {flash.brightest=std::min(16.f,peak);std::copy(d.begin(),d.end(),flash.position);for(unsigned c=0;c<3;++c)flash.rgb[c]=std::min(16.f,rgb[c]);}
            }
            ctx->Unmap(group.staging.Get(),face);
        }
        if(group.family==2) {flashes.observeSky(flash);return true;}
        for(unsigned i=0;i<NorthlightAuroraSource::SectorCount;++i) if(weights[i]>0)
            for(auto &c:value->radiance[i])c/=float(weights[i]);
        float peak=0;for(const auto &sector:value->radiance)for(float c:sector)peak=std::max(peak,c);
        if(peak<=1e-9f) {group.source.reset();return true;}
        value->selection=selection;value->revision=++revision;value->complete=true;
        if(!NorthlightAuroraSource::valid(*value))return false;
        group.source=std::move(value);group.sampled=now;return true;
    }
    void begin(ID3D11DeviceContext *ctx,const char *currentMap) {
        if(begun)return;begun=true;finished=false;now=GetTickCount64();
        if(map!=currentMap) {groups.clear();published.reset();map=currentMap;nextUpdate=0;++selection;flashes.reset();flashSelection.reset();}
        flashes.nextFrame();refresh=now>=nextUpdate;if(refresh)nextUpdate=now+250;
        for(auto &group:groups) {
            if(group.pending && read(ctx,group,false))group.pending=false;
            group.used=group.captured=group.complete=false;group.batches.clear();
        }
    }
    void observe(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,const DrawCall &call,unsigned family,unsigned batch,
                 const char *currentMap,const NorthlightAurora::Style &style,const float projection[3],const float inverse[16]) {
        begin(ctx,currentMap);if(finished || !project || !family || (family==1 && !style.enabled))return;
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
        auto &group=*at;group.used=true;if(family==1)group.batches.push_back(batch);
        if((family==1 && (!refresh || group.pending)) || group.batches.size()>128)return;
        const UINT n=family==1?32:64;
        if(scratch.size!=n && !scratch.create(dev,n))return;
        if(!group.image.texture && !group.image.create(dev,n))return;
        if(!group.staging) {D3D11_TEXTURE2D_DESC d{};group.image.texture->GetDesc(&d);d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&group.staging)))return;}
        ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11DepthStencilView> depth;ctx->OMGetRenderTargets(1,&target,&depth);
        ComPtr<ID3D11BlendState> blend;float factors[4];UINT mask;ctx->OMGetBlendState(&blend,factors,&mask);
        D3D11_BLEND_DESC bs{};if(blend)blend->GetDesc(&bs);const auto &rt=bs.RenderTarget[0];
        if(!rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || rt.DestBlend!=D3D11_BLEND_ONE ||
            (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA))return;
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
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);group.captured=true;
    }
    static int assetFamily(std::vector<unsigned> batches) {
        std::sort(batches.begin(),batches.end());
        for(unsigned i=0;i<std::size(NorthlightAuroraNative::AssetFamilies);++i) {
            const auto &family=NorthlightAuroraNative::AssetFamilies[i];
            if(batches.size()==family.count && std::equal(batches.begin(),batches.end(),NorthlightAuroraNative::AssetFamilyBatches+family.offset))return int(i);
        }return -1;
    }
    void finish(ID3D11DeviceContext *ctx,const float *eye) {
        if(!begun || finished)return;finished=true;
        std::array<unsigned,std::size(NorthlightAuroraNative::AssetFamilies)> seen{};
        for(auto &group:groups)if(group.used && group.family==1){const int f=assetFamily(group.batches);if(f>=0)++seen[f];}
        for(auto &group:groups) {
            if(group.family==1) {const int f=assetFamily(group.batches);group.complete=group.used && f>=0 && seen[f]==1;
                if(!group.complete){group.source.reset();continue;}}
            if(!group.captured)continue;
            ctx->CopyResource(group.staging.Get(),group.image.texture.Get());
            if(group.family==2)read(ctx,group,true);else group.pending=true;
        }
        auto result=std::make_shared<NorthlightAuroraSource::Snapshot>();result->selection=selection;result->complete=true;result->revision=14695981039346656037ull;
        bool any=false;
        for(const auto &group:groups)if(group.family==1 && group.complete && group.source && now-group.sampled<1500) {
            any=true;result->revision=(result->revision^group.source->revision)*1099511628211ull;
            for(unsigned i=0;i<result->radiance.size();++i)for(unsigned c=0;c<3;++c)result->radiance[i][c]+=group.source->radiance[i][c];
        }
        if(any && NorthlightAuroraSource::valid(*result))published=std::move(result);else published.reset();
        flashes.projectSky(nullptr,eye);static const std::vector<NorthlightLocalLights::Light> empty;
        flashes.publish(nullptr,0,empty,eye,flashSelection);
    }
    void nextFrame() {begun=finished=false;published.reset();flashes.outputCount=0;}
};
}
