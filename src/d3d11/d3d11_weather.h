#pragma once
#include "weather_effects.h"
#include "weather_detect.h"
#include "weather_texture_data.h"
#include "weather_shelter.h"
#include "menu_weather.h"
#include "weather_lens.h"
#include "weather_sand_lens.h"
#include "weather_lens_heat.h"
#include "../sky/stock_weather_art.h"
#include "LensVS.h"
#include "WeatherLensParticle.h"
#include "FrostVignette.h"
#include "SandLens.h"
#include "SnowQuality.h"
#include "RainQuality.h"
#include "SnowPerformance.h"
#include "RainPerformance.h"

namespace nl11 {
struct Weather {
    NorthlightWeather::Tracker tracker;
    NorthlightWeather::Sample observed;
    bool memoryEnabled=true;
    NorthlightWeather::State menuClimate;
    std::string menuScene;
    NorthlightWeather::Kind bound=NorthlightWeather::Kind::None;
    unsigned rainFog=1,heading=360,wind=100;
    bool rivulets=true,respond=true;
    bool performance=false,reportedPrecipitation=false,reportedNativeRain=false;
    bool capturedNativeRain=false,reportedRainSource=false,potentialMist=false,reportedMist=false;
    bool reportedStockAtlas[2]{},reportedWorldSnow=false,capturedWorldSnow=false;
    bool potentialStockSnow=false,reportedSnowShaderDraw=false,reportedSnowPipeline=false;
    struct TextureTag {NorthlightWeather::Kind kind=NorthlightWeather::Kind::None;bool mist=false,stockSnow=false;};
    static bool transparentParticles(ID3D11DeviceContext *ctx) {
        ComPtr<ID3D11DepthStencilState> depth;ctx->OMGetDepthStencilState(&depth,nullptr);
        ComPtr<ID3D11BlendState> blend;ctx->OMGetBlendState(&blend,nullptr,nullptr);
        if (!depth || !blend) return false;
        D3D11_DEPTH_STENCIL_DESC z{};depth->GetDesc(&z);
        D3D11_BLEND_DESC bs{};blend->GetDesc(&bs);
        return z.DepthEnable && !z.DepthWriteMask && bs.RenderTarget[0].BlendEnable;
    }
    static bool stockRainArt(uint64_t hash,unsigned format,unsigned w,unsigned h) {
        return NorthlightStockWeather::stockRainArt(hash,format,w,h);
    }
    static bool stockSnowArt(uint64_t hash,unsigned format,unsigned w,unsigned h) {
        return NorthlightStockWeather::stockSnowArt(hash,format,w,h);
    }
    bool rainMist(uint64_t hash,unsigned format,unsigned w,unsigned h) const {
        return NorthlightStockWeather::rainMist(hash,format,w,h,tracker.state().kind==NorthlightWeather::Kind::Rain,backdrop);
    }
    float particleSize[2]={1,1};
    float strength[3]={.6f,.6f,.6f},size[3]={1,1,1},frostStrength=1;
    ULONGLONG updated=0,backdropStarted=0,nextPrecipitationCapture=0;
    unsigned precipitationAttempts=0;
    NorthlightWeatherLens::State lens;
    NorthlightWeatherSand::State sand;
    unsigned sandPoints=0;
    bool backdrop=false;
    void setBackdrop(bool value) {
        if (backdrop==value) return;
        tracker={}; observed={}; lens={}; sand={}; motion={};
        updated=0; sandPoints=0; backdrop=value;
        backdropStarted=value?GetTickCount64():0;
        nextPrecipitationCapture=0;precipitationAttempts=0;reportedPrecipitation=false;
        menuScene.clear();menuClimate={};
    }
    bool setBackdropScene(const std::string &key) {
        if (key.empty() || !backdrop || key==menuScene) return false;
        menuScene=key;menuClimate=NorthlightMenu::backdropWeather(key);
        lens={};sand={};motion={};backdropStarted=GetTickCount64();
        nextPrecipitationCapture=0;precipitationAttempts=0;reportedPrecipitation=false;
        return true;
    }
    NorthlightWeatherMotion::Tracker motion;
    std::unique_ptr<NorthlightWeatherShelter::Worker> shelter;
    std::array<NorthlightWeatherLens::Instance,NorthlightWeatherLens::VisibleCapacity> particles;
    Pass beads,frost,dust;
    Pass precipitation[2];
    ComPtr<ID3D11BlendState> blend,premultiplied;
    ComPtr<ID3D11BlendState> nativeRainSource,nativeRainAlpha;
    D3D11_RENDER_TARGET_BLEND_DESC rainSourceDesc{};
    enum Art { FrostArt, NoiseArt, SnowArt };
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
        D3D11_INPUT_ELEMENT_DESC elements[6];
        for (UINT i=0;i<6;++i)
            elements[i]={"TEXCOORD",i,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16*i,D3D11_INPUT_PER_INSTANCE_DATA,1};
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR; sampler.MaxLOD=D3D11_FLOAT32_MAX;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(d->CreateSamplerState(&sampler,&artSampler))) return false;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        if (FAILED(d->CreateBlendState(&bs,&blend))) return false;
        rt.SrcBlend=D3D11_BLEND_ONE;
        return SUCCEEDED(d->CreateSamplerState(&sampler,&noiseSampler)) && SUCCEEDED(d->CreateBlendState(&bs,&premultiplied)) &&
            (performance?precipitation[0].create(d,bytes_RainPerformance):precipitation[0].create(d,bytes_RainQuality)) &&
            (performance?precipitation[1].create(d,bytes_SnowPerformance):precipitation[1].create(d,bytes_SnowQuality)) &&
            beads.create(d,bytes_WeatherLensParticle) && frost.create(d,bytes_FrostVignette) && dust.create(d,bytes_SandLens) &&
            SUCCEEDED(d->CreateBuffer(&vb,nullptr,&vertices)) &&
            SUCCEEDED(d->CreateVertexShader(bytes_LensVS,sizeof bytes_LensVS,nullptr,&vs)) &&
            SUCCEEDED(d->CreateInputLayout(elements,6,bytes_LensVS,sizeof bytes_LensVS,&layout));
    }
    bool loadArt(ID3D11Device *d,unsigned index) {
        if (art[index]) return true;
        using namespace NorthlightWeatherArt;
        UINT w=index==SnowArt?kSnowWidth:index==NoiseArt?kNoiseWidth:kFrostWidth;
        UINT h=index==SnowArt?kSnowHeight:index==NoiseArt?kNoiseHeight:kFrostHeight;
        const auto width=w,height=h;
        const BYTE *data=index==SnowArt?kSnowTexels:index==NoiseArt?kNoiseTexels:kFrostTexels;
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
        if (!observed.memory && sandPoints && !observed.draws) {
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
    static UINT primitives(UINT vertices,D3D11_PRIMITIVE_TOPOLOGY topology) {
        if (topology==D3D11_PRIMITIVE_TOPOLOGY_POINTLIST) return vertices;
        if (topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return vertices>2?vertices-2:0;
        return topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST?vertices/3:0;
    }
    void count(UINT primitives,UINT instances,NorthlightWeather::Kind kind) {
        if (kind==NorthlightWeather::Kind::None || !primitives) return;
        observed.kind=kind; ++observed.draws; observed.primitives+=primitives*instances;
    }
    // Keep the native rain geometry, alpha test and depth. D3D9 rain ties alpha
    // to the colour factors unless the material enables separate alpha blending.
    bool drawNativeRain(ID3D11Device *dev,ID3D11DeviceContext *ctx,const DrawCall &call,
                        D3D11_RENDER_TARGET_BLEND_DESC &original,NorthlightWeather::Kind kind) {
        if (kind!=NorthlightWeather::Kind::Rain) return false;
        ComPtr<ID3D11BlendState> source;
        float factor[4]; UINT mask;
        ctx->OMGetBlendState(&source,factor,&mask);
        if (!source) return false;
        if (source!=nativeRainSource || !nativeRainAlpha) {
            D3D11_BLEND_DESC desc{};source->GetDesc(&desc);
            auto &rt=desc.RenderTarget[0];
            // An unrecognized material sharing the dimensions of the rain strip keeps its own blend.
            if (!rt.BlendEnable) return false;
            namespace SW=NorthlightStockWeather;
            const auto fac=[](D3D11_BLEND b){return b==D3D11_BLEND_DEST_COLOR?SW::Factor::DestColor:b==D3D11_BLEND_SRC_COLOR?SW::Factor::SrcColor:
                b==D3D11_BLEND_SRC_ALPHA?SW::Factor::SrcAlpha:b==D3D11_BLEND_INV_SRC_ALPHA?SW::Factor::InvSrcAlpha:
                b==D3D11_BLEND_DEST_ALPHA?SW::Factor::DestAlpha:SW::Factor::Other;};
            const auto opr=[](D3D11_BLEND_OP o){return o==D3D11_BLEND_OP_ADD?SW::Op::Add:SW::Op::Other;};
            const SW::Blend in{fac(rt.SrcBlend),fac(rt.DestBlend),opr(rt.BlendOp),fac(rt.SrcBlendAlpha),fac(rt.DestBlendAlpha),opr(rt.BlendOpAlpha)};
            SW::Blend rewritten;
            if (!SW::rainBlend(in,rewritten)) return false;
            rainSourceDesc=rt;
            rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
            if (rewritten.srcAlpha!=in.srcAlpha || rewritten.dstAlpha!=in.dstAlpha) {
                rt.SrcBlendAlpha=D3D11_BLEND_SRC_ALPHA;rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
            }
            ComPtr<ID3D11BlendState> alpha;
            if (FAILED(dev->CreateBlendState(&desc,&alpha))) return false;
            nativeRainSource=std::move(source);nativeRainAlpha=std::move(alpha);
        }
        original=rainSourceDesc;
        ctx->OMSetBlendState(nativeRainAlpha.Get(),factor,mask);
        call.submitNative(ctx);
        ctx->OMSetBlendState(nativeRainSource.Get(),factor,mask);
        return true;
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
        motion.update(NorthlightWeatherMotion::camera(world),unsigned(weather.kind),heading,wind,respond,updated*.001,weather.intensity);
        float heat=0;
        if (snowing && lights) heat=NorthlightWeatherLensHeat::sample(*lights,world[6],nullptr,[&](const float *eye,const float *light){
            NorthlightGI::Vec3 start(eye[0],eye[1],eye[2]),delta(light[0]-eye[0],light[1]-eye[1],light[2]-eye[2]);
            const float distance=std::sqrt(dot(delta,delta));
            return distance>.1f && geometry->occluded(start,delta*(1.f/distance),distance-.1f);
        });
        return drawLens(dev,ctx,renderer,color,weather,heat,updated*.001);
    }
    bool backdropExposed(const std::shared_ptr<const NorthlightGI::BVH> &geometry,const char *map,const float *eye,ULONGLONG now) {
        const auto &weather=menuClimate;
        if (!backdrop || weather.blend<=0 || (weather.kind!=NorthlightWeather::Kind::Rain &&
            weather.kind!=NorthlightWeather::Kind::Snow) || !geometry) return false;
        if (!shelter) shelter=std::make_unique<NorthlightWeatherShelter::Worker>();
        return shelter->sample(geometry,{eye[0],eye[1],eye[2]},map,now);
    }

    bool drawPrecipitation(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                           ID3D11ShaderResourceView *depth,const float (&world)[256][4],float seconds) {
        const auto &weather=backdrop?menuClimate:tracker.state();
        const bool snow=weather.kind==NorthlightWeather::Kind::Snow;
        if ((!snow && weather.kind!=NorthlightWeather::Kind::Rain) || !depth || weather.blend<=0 ||
            (snow && !loadArt(dev,SnowArt))) return false;
        float c[256][4]{};
        std::copy_n(world[0],4,c[0]);std::copy_n(world[1],3,c[1]);c[1][3]=seconds;
        c[2][0]=world[1][3];c[2][1]=world[2][0];
        c[3][0]=weather.blend*(.35f+.65f*weather.intensity);c[3][1]=float(snow);c[3][2]=particleSize[snow]-1;
        std::memcpy(c[4],world[3],64);std::copy_n(world[18],3,c[8]);std::copy_n(world[17],3,c[9]);
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(renderer.state.Get(),&previous);ctx->ClearState();
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->PSSetSamplers(2,1,artSampler.GetAddressOf());ctx->PSSetSamplers(3,1,renderer.point.GetAddressOf());
        ctx->OMSetBlendState(premultiplied.Get(),nullptr,~0u);
        precipitation[snow].draw(ctx,color,renderer.targets.w,renderer.targets.h,nullptr,depth,art[SnowArt].Get());
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
        return true;
    }

    bool renderBackdrop(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color) {
        const auto &weather=menuClimate;
        if (!color || weather.blend<=0 || weather.kind==NorthlightWeather::Kind::None) return false;
        ComPtr<ID3D11Resource> resource; ComPtr<ID3D11Texture2D> texture;
        color->GetResource(&resource); if (FAILED(resource.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        D3D11_RENDER_TARGET_VIEW_DESC view{}; color->GetDesc(&view);
        const auto &t=renderer.targets;
        if (t.w!=desc.Width || t.h!=desc.Height || t.colorFormat!=view.Format ||
            t.samples.Count!=desc.SampleDesc.Count || t.samples.Quality!=desc.SampleDesc.Quality) {
            auto depth=desc; depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
            if (!renderer.targets.prepare(dev,desc,view.Format,depth)) return false;
        }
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
        NorthlightWeatherLens::Batch batch;
        if (sandy) {
            if (!strength[kind] || !loadArt(dev,NoiseArt)) return false;
            sand.advance(seconds,weather.intensity,aspect,size[kind],motion.flow);
            sand.particles(batch);
        } else {
            const bool channels=snowing || rivulets;
            lens.advance(seconds,weather.intensity,snowing,heat,aspect,size[kind],channels,motion.flow);
            if (strength[kind]) lens.particles(channels,batch);
        }
        const unsigned n=batch.count;
        float coating=snowing?lens.frost*std::clamp(frostStrength*amount,0.f,1.f):0;
        if (snowing && n) loadArt(dev,SnowArt);
        if (coating && !loadArt(dev,FrostArt)) coating=0;
        if (!n && !coating && !sandy) return false;
        FamilyPass timing(renderer.costs.get(),CostFamily::ScreenWeather,
            snowing?"Snow lens":sandy?"Sand lens":"Rain lens");
        float c[256][4]{};
        const float visibility=strength[kind]*amount;
        const auto params=sandy?sand.parameters(visibility,weather.intensity):
            NorthlightWeatherLens::Parameters::glass(visibility,aspect,weather.intensity,coating);
        params.write(c);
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
            dust.draw(ctx,color,t.w,t.h,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,art[NoiseArt].Get());
        }
        if (n) {
            batch.expand(particles,t.h,sandy?sand.aspect:lens.aspect);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx->Map(vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) {
                std::memcpy(mapped.pData,particles.data(),n*sizeof(particles[0])); ctx->Unmap(vertices.Get(),0);
                UINT stride=sizeof(particles[0]),offset=0; ctx->IASetInputLayout(layout.Get());
                ctx->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset); ctx->VSSetShader(vs.Get(),nullptr,0);
                ctx->PSSetShaderResources(beads.scene,1,t.scene.srv.GetAddressOf());
                ctx->PSSetShaderResources(beads.ambient,1,art[SnowArt].GetAddressOf());
                ctx->PSSetShaderResources(beads.noise,1,art[NoiseArt].GetAddressOf());
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
                ctx->PSSetShader(beads.shader.Get(),nullptr,0); ctx->DrawInstanced(4,n,0,0);
            }
        }
        if (coating>0) {
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->IASetInputLayout(nullptr); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            frost.draw(ctx,color,t.w,t.h,t.scene.srv.Get(),nullptr,art[FrostArt].Get());
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
