#pragma once
#include "weather_effects.h"
#include "weather_detect.h"
#include "weather_texture_data.h"
#include "weather_shelter.h"
#include "menu_weather.h"
#include "weather_lens.h"
#include "weather_sand_lens.h"
#include "weather_lens_heat.h"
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
        // Stock RainDrop01 and RainDropRed01, including resources uploaded as decoded BGRA.
        if (h!=8*w || (w!=4 && w!=8 && w!=16)) return false;
        const unsigned level=w==4?0:w==8?1:2;
        constexpr uint64_t regular[]={0x48bddb4cc6574852ull,0x3110f4fbdde8a992ull,0xde9331cb560b9814ull};
        constexpr uint64_t red[]={0x8bbcc42d819207cfull,0xa37a1f1f74751c49ull,0xfe621c73366e6ffcull};
        constexpr uint64_t regularBGRA[]={0x541215fa767d1df9ull,0xc9bd4d293015abe6ull,0x781f523102d1de69ull};
        constexpr uint64_t redBGRA[]={0x4242cd30979b5bafull,0xf9dbbbc4dec9146bull,0x6301d69b671bcac4ull};
        return (format==0x33545844 && hash==regular[level]) || (format==0x35545844 && hash==red[level]) ||
               (format==21 && (hash==regularBGRA[level] || hash==redBGRA[level]));
    }
    static bool stockSnowArt(uint64_t hash,unsigned format,unsigned w,unsigned h) {
        if (w!=h || (w!=16 && w!=32 && w!=64)) return false;
        const unsigned level=w==16?0:w==32?1:2;
        constexpr uint64_t compressed[]={0x6298e6913bd39d70ull,0xd2b3bd323266bc3aull,0x50aa504baa78b237ull};
        constexpr uint64_t bgra[]={0x788f508773077658ull,0x069cffc0f345604eull,0x82892601493d1ba5ull};
        return (format==0x33545844 && hash==compressed[level]) || (format==21 && hash==bgra[level]);
    }
    bool rainMist(uint64_t hash,unsigned format,unsigned w,unsigned h) const {
        if (backdrop || tracker.state().kind!=NorthlightWeather::Kind::Rain || format!=21 || h!=4*w) return false;
        // Logical BGRA mips shared by the client art's WeatherMistGrainy01 and SnowMist01.
        // The texture reader selects the first mip <= 32 pixels, or its last available mip.
        return (w==8 && hash==0x404641c553044cfcull) || (w==16 && hash==0x0a699dcbe5f63de8ull) ||
               (w==32 && hash==0xf4e11d9b490f58f3ull);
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
    std::array<NorthlightWeatherLens::Vertex,NorthlightWeatherLens::MaxVertices> particles;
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
        if (FAILED(d->CreateBlendState(&bs,&blend))) return false;
        rt.SrcBlend=D3D11_BLEND_ONE;
        return SUCCEEDED(d->CreateSamplerState(&sampler,&noiseSampler)) && SUCCEEDED(d->CreateBlendState(&bs,&premultiplied)) &&
            (performance?precipitation[0].create(d,bytes_RainPerformance):precipitation[0].create(d,bytes_RainQuality)) &&
            (performance?precipitation[1].create(d,bytes_SnowPerformance):precipitation[1].create(d,bytes_SnowQuality)) &&
            beads.create(d,bytes_WeatherLensParticle) && frost.create(d,bytes_FrostVignette) && dust.create(d,bytes_SandLens) &&
            SUCCEEDED(d->CreateBuffer(&vb,nullptr,&vertices)) &&
            SUCCEEDED(d->CreateVertexShader(bytes_LensVS,sizeof bytes_LensVS,nullptr,&vs)) &&
            SUCCEEDED(d->CreateInputLayout(elements,4,bytes_LensVS,sizeof bytes_LensVS,&layout));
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
            if (!rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD ||
                rt.SrcBlend!=D3D11_BLEND_DEST_COLOR || rt.DestBlend!=D3D11_BLEND_SRC_COLOR) return false;
            rainSourceDesc=rt;
            rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
            if (rt.BlendOpAlpha==D3D11_BLEND_OP_ADD && rt.SrcBlendAlpha==D3D11_BLEND_DEST_ALPHA &&
                rt.DestBlendAlpha==D3D11_BLEND_SRC_ALPHA) {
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
        NorthlightSurfaceFrame frame{};
        std::copy_n(world[1],3,frame.c[1]); std::memcpy(frame.c[4],world[3],64);
        motion.update(frame,unsigned(weather.kind),heading,wind,respond,updated*.001,weather.intensity);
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
        unsigned n=0;
        if (sandy) {
            if (!strength[kind] || !loadArt(dev,NoiseArt)) return false;
            sand.advance(seconds,weather.intensity,aspect,size[kind],motion.flow);
            n=sand.vertices(particles.data(),t.h);
        } else {
            const bool channels=snowing || rivulets;
            lens.advance(seconds,weather.intensity,snowing,heat,aspect,size[kind],channels,motion.flow);
            if (strength[kind]) n=lens.vertices(particles.data(),t.h,channels);
        }
        float coating=snowing?lens.frost*std::clamp(frostStrength*amount,0.f,1.f):0;
        if (coating && !loadArt(dev,FrostArt)) coating=0;
        if (!n && !coating && !sandy) return false;
        float c[256][4]{};
        c[10][0]=sandy?2.f:0.f; c[10][1]=strength[kind]*amount; c[10][2]=aspect; c[10][3]=weather.intensity;
        c[11][0]=coating; c[11][1]=sandy?std::clamp(c[10][1],0.f,1.f):0;
        c[11][2]=sand.driftX; c[11][3]=sand.driftY;
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (!sandy) {
            ComPtr<ID3D11Resource> src; color->GetResource(&src);
            if (t.samples.Count>1) ctx->ResolveSubresource(t.scene.texture.Get(),0,src.Get(),0,t.colorFormat);
            else ctx->CopyResource(t.scene.texture.Get(),src.Get());
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[]={renderer.linear.Get(),artSampler.Get(),nullptr,nullptr,noiseSampler.Get()};
        ctx->PSSetSamplers(0,5,samplers); ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        D3D11_VIEWPORT vp{0,0,float(t.w),float(t.h),0,1}; ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&color,nullptr);
        if (sandy) {
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            dust.draw(ctx,color,t.w,t.h,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,art[NoiseArt].Get());
        }
        if (n) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx->Map(vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) {
                std::memcpy(mapped.pData,particles.data(),n*sizeof(particles[0])); ctx->Unmap(vertices.Get(),0);
                UINT stride=sizeof(particles[0]),offset=0; ctx->IASetInputLayout(layout.Get());
                ctx->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset); ctx->VSSetShader(vs.Get(),nullptr,0);
                ctx->PSSetShaderResources(beads.scene,1,t.scene.srv.GetAddressOf());
                ctx->PSSetShaderResources(beads.noise,1,art[NoiseArt].GetAddressOf());
                ctx->PSSetShader(beads.shader.Get(),nullptr,0); ctx->Draw(n,0);
            }
        }
        if (coating>0) {
            ctx->IASetInputLayout(nullptr); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            frost.draw(ctx,color,t.w,t.h,t.scene.srv.Get(),nullptr,art[FrostArt].Get());
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
