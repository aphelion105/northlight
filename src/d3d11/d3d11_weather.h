#pragma once
#include "weather_effects.h"
#include "weather_detect.h"
#include "weather_texture_data.h"
#include "weather_shelter.h"
#include "weather_lens.h"
#include "weather_sand_lens.h"
#include "weather_lens_heat.h"
#include "LensVS.h"
#include "WeatherLensParticle.h"
#include "FrostVignette.h"
#include "SandLens.h"

namespace nl11 {
struct Weather {
    NorthlightWeather::Tracker tracker;
    NorthlightWeather::Sample observed;
    NorthlightWeather::Kind bound=NorthlightWeather::Kind::None;
    unsigned rainFog=1,heading=360,wind=100;
    bool rivulets=true,respond=true;
    float strength[3]={.6f,.6f,.6f},size[3]={1,1,1},frostStrength=1;
    ULONGLONG updated=0;
    NorthlightWeatherLens::State lens;
    NorthlightWeatherSand::State sand;
    unsigned sandPoints=0;
    bool backdrop=false;
    void setBackdrop(bool value) {
        if (backdrop==value) return;
        tracker={}; observed={}; lens={}; sand={}; motion={};
        updated=0; sandPoints=0; backdrop=value;
    }
    NorthlightWeatherMotion::Tracker motion;
    std::unique_ptr<NorthlightWeatherShelter::Worker> shelter;
    std::array<NorthlightWeatherLens::Vertex,NorthlightWeatherLens::MaxVertices> particles;
    Pass beads,frost,dust;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11ShaderResourceView> art[3];
    ComPtr<ID3D11SamplerState> artSampler,noiseSampler;
    ComPtr<ID3D11Buffer> vertices;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11InputLayout> layout;
    bool init(ID3D11Device *d) {
        D3D11_BLEND_DESC bs{};
        auto &rt=bs.RenderTarget[0]; rt.BlendEnable=TRUE; rt.RenderTargetWriteMask=7;
        rt.SrcBlend=D3D11_BLEND_SRC_ALPHA; rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        rt.SrcBlendAlpha=D3D11_BLEND_ONE; rt.DestBlendAlpha=D3D11_BLEND_ZERO; rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        D3D11_BUFFER_DESC vb{}; vb.ByteWidth=sizeof(particles); vb.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        vb.Usage=D3D11_USAGE_DYNAMIC; vb.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        D3D11_INPUT_ELEMENT_DESC elements[]={
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32B32A32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",3,DXGI_FORMAT_R32G32B32A32_FLOAT,0,48,D3D11_INPUT_PER_VERTEX_DATA,0}};
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR; sampler.MaxLOD=D3D11_FLOAT32_MAX;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(d->CreateSamplerState(&sampler,&artSampler))) return false;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        return SUCCEEDED(d->CreateSamplerState(&sampler,&noiseSampler)) && SUCCEEDED(d->CreateBlendState(&bs,&blend)) &&
            beads.create(d,bytes_WeatherLensParticle) && frost.create(d,bytes_FrostVignette) && dust.create(d,bytes_SandLens) &&
            SUCCEEDED(d->CreateBuffer(&vb,nullptr,&vertices)) &&
            SUCCEEDED(d->CreateVertexShader(bytes_LensVS,sizeof bytes_LensVS,nullptr,&vs)) &&
            SUCCEEDED(d->CreateInputLayout(elements,4,bytes_LensVS,sizeof bytes_LensVS,&layout));
    }
    bool loadArt(ID3D11Device *d,unsigned index) {
        if (art[index]) return true;
        using namespace NorthlightWeatherArt;
        UINT w=index==2?kNoiseWidth:index?kSnowWidth:kFrostWidth;
        UINT h=index==2?kNoiseHeight:index?kSnowHeight:kFrostHeight;
        const auto width=w,height=h; const BYTE *data=index==2?kNoiseTexels:index?kSnowTexels:kFrostTexels;
        std::vector<D3D11_SUBRESOURCE_DATA> levels;
        for (;;) {
            levels.push_back({data,w,0});
            if (w==1 && h==1) break;
            data+=w*h; w=std::max(1u,w/2); h=std::max(1u,h/2);
        }
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=width; desc.Height=height; desc.ArraySize=desc.SampleDesc.Count=1;
        desc.MipLevels=UINT(levels.size()); desc.Format=DXGI_FORMAT_R8_UNORM; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(d->CreateTexture2D(&desc,levels.data(),&texture)) && SUCCEEDED(d->CreateShaderResourceView(texture.Get(),nullptr,&art[index]));
    }
    void frame() {
        if (sandPoints && !observed.draws) {
            // The fixed-function sand path emits up to 6000 grains/second with a lifetime near 3.2 seconds.
            observed.kind=observed.memoryKind=NorthlightWeather::Kind::Sand; observed.memory=true;
            observed.memoryIntensity=std::min(1.f,sandPoints/(6000.f*3.2f)); observed.draws=1; observed.primitives=sandPoints;
        }
        auto now=GetTickCount64(); tracker.frame(observed,updated?float(now-updated)*.001f:0); updated=now; observed={}; sandPoints=0;
    }
    void countSand(ID3D11DeviceContext *ctx,const DrawCall &call,ID3D11DepthStencilView *depth) {
        if (call.indexed || call.instances!=1 || call.first || !call.count || call.count>6144) return;
        D3D11_PRIMITIVE_TOPOLOGY topology; ctx->IAGetPrimitiveTopology(&topology);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_POINTLIST) return;
        UINT stride=0; ctx->IAGetVertexBuffers(0,1,nullptr,&stride,nullptr);
        if (stride!=16) return; // Sand uses position and packed colour. Native point snow uses position, normal and UV.
        ComPtr<ID3D11DepthStencilView> target; ctx->OMGetRenderTargets(0,nullptr,&target);
        ComPtr<ID3D11DepthStencilState> zs; ctx->OMGetDepthStencilState(&zs,nullptr);
        ComPtr<ID3D11BlendState> bs; ctx->OMGetBlendState(&bs,nullptr,nullptr);
        if (target.Get()!=depth || !zs || !bs) return;
        D3D11_BLEND_DESC b{}; bs->GetDesc(&b); D3D11_DEPTH_STENCIL_DESC z{}; zs->GetDesc(&z);
        const auto &rt=b.RenderTarget[0];
        if (z.DepthEnable && !z.DepthWriteMask && rt.BlendEnable && rt.BlendOp==D3D11_BLEND_OP_ADD &&
            rt.SrcBlend==D3D11_BLEND_SRC_ALPHA && rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA) sandPoints+=call.count;
    }
    void count(UINT vertices,UINT instances) {
        if (bound==NorthlightWeather::Kind::None) return;
        observed.kind=bound; ++observed.draws; observed.primitives+=(vertices/3)*instances;
    }
    bool render(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,const float (*world)[4],
                const std::shared_ptr<const NorthlightGI::BVH> &geometry,const char *map,
                const std::vector<NorthlightLocalLights::Light> *lights) {
        const auto &weather=tracker.state();
        if (weather.blend<=0 || !geometry) return false;
        const bool snowing=weather.kind==NorthlightWeather::Kind::Snow;
        const bool sandy=weather.kind==NorthlightWeather::Kind::Sand;
        if (!strength[sandy?2:snowing] && !(snowing && frostStrength)) return false;
        if (!shelter) shelter=std::make_unique<NorthlightWeatherShelter::Worker>();
        if (!shelter->sample(geometry,{world[6][0],world[6][1],world[6][2]},map,updated)) return false;
        NorthlightSurfaceFrame frame{};
        std::copy_n(world[1],3,frame.c[1]); std::memcpy(frame.c[4],world[3],64);
        motion.update(frame,unsigned(weather.kind),heading,wind,respond,updated*.001,weather.intensity);
        float heat=0;
        if (snowing && lights) heat=NorthlightWeatherLensHeat::sample(*lights,world[6],nullptr,[&](const float *eye,const float *light){
            NorthlightGI::Vec3 start(eye[0],eye[1],eye[2]),delta(light[0]-eye[0],light[1]-eye[1],light[2]-eye[2]);
            const float distance=std::sqrt(dot(delta,delta));
            return distance>.1f && geometry->occluded(start,delta,distance-.1f);
        });
        return drawLens(dev,ctx,renderer,color,weather,heat,updated*.001);
    }
    bool renderBackdrop(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color) {
        const auto &weather=tracker.state();
        if (!color || weather.blend<=0 || weather.kind==NorthlightWeather::Kind::None) return false;
        ComPtr<ID3D11Resource> resource; ComPtr<ID3D11Texture2D> texture;
        color->GetResource(&resource); if (FAILED(resource.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        D3D11_RENDER_TARGET_VIEW_DESC view{}; color->GetDesc(&view);
        auto depth=desc; depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
        if (!renderer.targets.prepare(dev,desc,view.Format,depth)) return false;
        // Native backdrop particles establish exposure to weather. Lens-space
        // accumulation uses the actual viewport and elapsed time.
        return drawLens(dev,ctx,renderer,color,weather,0,GetTickCount64()*.001);
    }
    bool drawLens(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                  const NorthlightWeather::State &weather,float heat,double seconds) {
        auto &t=renderer.targets;
        if (!t.w || !t.h || !color || weather.blend<=0 || weather.kind==NorthlightWeather::Kind::None) return false;
        const bool snowing=weather.kind==NorthlightWeather::Kind::Snow,sandy=weather.kind==NorthlightWeather::Kind::Sand;
        const unsigned kind=sandy?2:snowing;
        const float aspect=float(t.w)/t.h,amount=weather.blend*(.35f+.65f*weather.intensity);
        unsigned n=0;
        if (sandy) {
            if (!strength[kind] || !loadArt(dev,2)) return false;
            sand.advance(seconds,weather.intensity,aspect,size[kind],motion.flow);
            n=sand.vertices(particles.data(),t.h);
        } else {
            lens.advance(seconds,weather.intensity,snowing,heat,aspect,size[kind],rivulets,motion.flow);
            if (strength[kind]) n=lens.vertices(particles.data(),t.h,rivulets);
            if (n && (snowing || lens.fadeCount || std::any_of(lens.drops.begin(),lens.drops.begin()+lens.count,
                [](const auto &p){return p.visualSnow>0;})) && !loadArt(dev,1)) n=0;
        }
        float coating=snowing?lens.frost*std::clamp(frostStrength*amount,0.f,1.f):0;
        if (coating && !loadArt(dev,0)) coating=0;
        if (!n && !coating && !sandy) return false;
        float c[256][4]{};
        c[10][0]=sandy?2.f:0.f; c[10][1]=strength[kind]*amount; c[10][2]=aspect; c[10][3]=weather.intensity;
        c[11][0]=coating; c[11][1]=sandy?std::clamp(c[10][1],0.f,1.f):0;
        c[11][2]=float(sandy?sand.clock.elapsed:lens.clock.elapsed); c[11][3]=size[kind];
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (!sandy) {
            ComPtr<ID3D11Resource> src; color->GetResource(&src);
            if (t.samples.Count>1) ctx->ResolveSubresource(t.scene.texture.Get(),0,src.Get(),0,t.colorFormat);
            else ctx->CopyResource(t.scene.texture.Get(),src.Get());
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[]={renderer.linear.Get(),artSampler.Get(),artSampler.Get(),nullptr,noiseSampler.Get()};
        ctx->PSSetSamplers(0,5,samplers); ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        D3D11_VIEWPORT vp{0,0,float(t.w),float(t.h),0,1}; ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&color,nullptr);
        if (sandy) {
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            dust.draw(ctx,color,t.w,t.h,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,art[2].Get());
        }
        if (n) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx->Map(vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) {
                std::memcpy(mapped.pData,particles.data(),n*sizeof(particles[0])); ctx->Unmap(vertices.Get(),0);
                UINT stride=sizeof(particles[0]),offset=0; ctx->IASetInputLayout(layout.Get());
                ctx->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset); ctx->VSSetShader(vs.Get(),nullptr,0);
                ctx->PSSetShaderResources(beads.scene,1,t.scene.srv.GetAddressOf()); ctx->PSSetShaderResources(beads.ambient,1,art[1].GetAddressOf());
                ctx->PSSetShaderResources(beads.noise,1,art[2].GetAddressOf());
                ctx->PSSetShader(beads.shader.Get(),nullptr,0); ctx->Draw(n,0);
            }
        }
        if (coating>0) {
            ctx->IASetInputLayout(nullptr); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            frost.draw(ctx,color,t.w,t.h,t.scene.srv.Get(),nullptr,art[0].Get());
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
