// The Python fixture supplies the hidden D3D9 device and fullscreen helpers.
#include "host_passes.h"
#include "surface_depth.h"

// Observe the exact record the adapter sends, including legacy cores whose
// size checks reject a newer tail. No live client or water DLL is required.
struct WaterHostFrame {};
struct WaterHostContext {
    uint32_t size{};
    IDirect3DTexture9* opaque{};
    water::SurfaceFog fog{};
};
static WaterHostContext compositeInput(IDirect3DDevice9* device, unsigned version, const WaterHostResources& resources,
                                       IDirect3DTexture9* opaque, water::SurfaceFog fog, unsigned stencil, IDirect3DTexture9** diffuse=nullptr){
    static WaterHostContext record;
    record={};
    WaterHostAPI api{};
    api.create=[](IDirect3DDevice9*,const char*){return &record;};
    api.end_frame=api.destroy=[](WaterHostContext*){return 1;};
    api.release_frame=[](WaterHostFrame*){};
    api.begin_frame=[](WaterHostContext*,WaterHostFrame*,WaterHostStamp* stamp){*stamp={1,1,1};return 1;};
    api.draw=[](WaterHostContext* context,WaterHostStamp,WaterHostPass pass,const WaterHostResources* input,int){
        if(pass==WaterHostCompositeWater){
            context->size=input->size;
            if(input->size>=sizeof(WaterHostFogResources))
                context->fog=reinterpret_cast<const WaterHostFogResources*>(input)->fog;
            if(input->size>=sizeof(WaterHostSurfaceResources))
                context->opaque=reinterpret_cast<const WaterHostSurfaceResources*>(input)->opaqueDepth;
            if(input->size==sizeof(WaterHostLightingResources))
                *reinterpret_cast<const WaterHostLightingResources*>(input)->diffuse=context->opaque;
        }
        return 1;
    };
    WaterHostLiquidAPI liquid{version,sizeof(WaterHostLiquidAPI)};
    liquid.composite_masked_water=[](WaterHostContext* context,WaterHostStamp,const WaterHostResources* input,uint32_t bit){
        assert(bit==4&&input->size>=sizeof(WaterHostSurfaceResources));
        context->size=input->size;
        if(input->size==sizeof(WaterHostLightingResources))
            *reinterpret_cast<const WaterHostLightingResources*>(input)->diffuse=input->nativeWater;
        context->opaque=reinterpret_cast<const WaterHostSurfaceResources*>(input)->opaqueDepth;
        return 1;
    };
    WaterHostPasses passes;
    WaterHostFrame frame;
    assert(passes.Initialise(&api,device,nullptr,nullptr,nullptr,nullptr,&liquid));
    assert(passes.Begin(WaterHostFrameRef(&api,&frame)));
    assert(passes.BeforeLiquid(resources)&&passes.AfterLiquid(resources,true,stencil,fog,opaque,diffuse));
    return record;
}

int main(int argc,char** argv){
    assert(argc==3);
    GPU gpu(argv[1]);
    const std::string dir=argv[2];
    using F=std::array<float,4>;
    constexpr unsigned size=16,x=8,y=13;
    constexpr float step=1.f/size;
    const F material{.5f,.25f,.125f,1},room{.125f,.5f,.25f,1},sky{.25f,.125f,.875f,1};
    Constants c{};
    c[0]={0,0,size,size};c[1]={step,step,1,1};c[2]={1,1,0,0};c[3]={1,-.1f,.99999f,1};
    c[4]={1,0,0,0};c[5]={0,0,1,0};c[6]={0,1,0,0};c[7]={0,0,2,1};
    c[8]={0,8,8,1};c[9]={0,.6f,.2f,1};c[10]={.6f,1,0,1};c[11]={0,0,1,1};
    c[13]={.25f,.25f,.25f,1};c[16]=c[4];c[17]=c[5];c[18]=c[6];c[19]={0,-2,0,1};
    c[21]={.17f,.3f,.33f,100};c[22]={.02f,.06f,.075f,6};c[23]={32,.4f,0,1};
    c[25]={1,1,.45f,10};c[28]={0,0,0,40};c[32]={.4f,0,0,1};c[33]={.2f,.1f,.65f,0};
    c[45]={2,0,0,0};c[46]={size,size,1,0};c[47]={0,1,0,0};c[48]={0,1,1,0};
    c[56]={0,.01f,6,0};c[65]={size,size,step,step};c[66]={0,1,-.1f,3};
    c[67]={0,0,1,1};c[76]={1,1,0,0};c[77]={1,0,0,0};c[79]={0,0,size,size};
    c[80]={1,1,10,-1};c[81]={0,.01f,0,0};c[90]={0,1,0,0};
    auto solid=[&](F value){return gpu.tex(rgbaImage(1,1,[&](unsigned,unsigned){return value;}));};
    auto* black=solid({});for(unsigned i=0;i<16;++i)gpu.bind(i,black);
    gpu.bind(2,solid(room));gpu.bind(3,solid(room));
    gpu.bind(12,solid(material));gpu.bind(13,solid({.975f,0,0,0}));
    // At z=2 above the plane the test ray reaches water after 2/.6875
    // view units. A mirrored point at view depth 4 projects onto dry land.
    auto depths=[&](float wall,bool wet){
        for(unsigned slot=0;slot<2;++slot)
            gpu.bind(slot,gpu.tex(rgbaImage(size,size,[&](unsigned i,unsigned j){
                if(i==x&&j==y)return F{slot?.9875f:1-.1f*.6875f/2,0,0,0};
                return F{!slot&&wet?.95f:wall,0,0,0};
            })));
    };
    auto read=[&](IDirect3DPixelShader9* shader,unsigned target=0){
        auto pixels=gpu.capture(shader,c,size,size,target);
        F v;std::copy_n(&pixels[4*(y*size+x)],4,v.data());
        for(float f:v)assert(std::isfinite(f));
        return v;
    };
    auto closeColour=[](F a,F b){
        for(unsigned k=0;k<4;++k)if(std::abs(a[k]-b[k])>2e-4f)return false;
        return true;
    };
    auto* resolve=gpu.shader(dir+"/ps_reflection_scenery.bin");
    depths(.975f,false);
    gpu.bind(14,solid({-1,0,0,0}));
    const auto hit=read(resolve,1);
    assert(hit[2]==1&&closeColour(read(resolve),room));
    depths(.95f,false);assert(closeColour(read(resolve),material));  // Intervening wall.
    depths(1,false);assert(closeColour(read(resolve),material));     // Sky.
    depths(.975f,true);assert(closeColour(read(resolve),material)); // Another water pixel.
    depths(.975f,false);gpu.bind(14,solid({1,0,0,0}));
    auto outdoor=read(resolve,1);assert(!outdoor[2]&&closeColour(read(resolve),material));
    gpu.bind(14,black);
    auto* indoorHit=solid(hit);auto* openHit=solid(outdoor);
    auto* blue=solid(sky);auto* red=solid({.875f,.125f,.25f,1});
    for(auto name:{"ps_water","ps_water_fine","ps_water_moments","ps_water_moments_fine"}){
        auto* water=gpu.shader(dir+"/"+name+".bin");
        c[48][2]=1;
        gpu.bind(12,black);gpu.bind(13,openHit);gpu.bind(5,blue);
        assert(closeColour(read(water),sky));
        gpu.bind(13,indoorHit);
        auto miss=read(water);assert(!closeColour(miss,sky));
        gpu.bind(5,red);assert(closeColour(read(water),miss));
        gpu.bind(12,solid(room));assert(closeColour(read(water),room));
        // The real surface also has an atmospheric fade after Fresnel.
        c[48][2]=0;
        auto shaded=read(water);gpu.bind(5,blue);
        assert(closeColour(read(water),shaded));
        gpu.bind(13,openHit);auto outside=read(water);gpu.bind(5,red);
        assert(!closeColour(read(water),outside));
    }
    // At 78.39 yards the fading actor writes depth after the pre-water
    // wall at 81.17 yards. Only a genuinely nearer liquid can replace it.
    constexpr float actor=.9377431f,wall=.93782514f,nearZ=.2f,farZ=1327.51147f,span=.94f;
    constexpr float scale=span*farZ/(farZ-nearZ);
    c[3]={scale,-nearZ*scale,span,1};c[48][2]=1;
    auto depth=[&](float z){
        Image im{size,size,D3DFMT_R32F,4,std::vector<unsigned char>(size*size*4)};
        for(unsigned i=0;i<size*size;++i)std::memcpy(&im.pixels[i*4],&z,4);
        return gpu.tex(im);
    };
    auto *before=depth(wall),*current=depth(actor);
    Image coverage{size,size,D3DFMT_G32R32F,8,std::vector<unsigned char>(size*size*8)};
    auto wet=[&](unsigned i,unsigned j,float z){
        const float mask[2]={z,1};
        std::memcpy(&coverage.pixels[(j*size+i)*8],mask,8);
    };
    wet(2,1,60);wet(3,1,90);wet(4,1,78.396f);
    for(unsigned i=10;i<=12;++i)for(unsigned j=10;j<=12;++j)if(i!=11||j!=11)wet(i,j,60);
    water::SurfaceDepth surface;
    auto* mask=gpu.tex(coverage);
    auto* d=gpu.d;
    ok(d->BeginScene());
    auto* merged=surface.Build(d,current,mask,nearZ,farZ,0,span);
    ok(d->EndScene());assert(merged);
#ifndef _WIN64
    // Compare every raw depth bit, including the dry seam repaired above.
    Image scalar{size,size,D3DFMT_R32F,4,std::vector<unsigned char>(size*size*4)};
    for(unsigned i=0;i<size*size;++i)std::memcpy(&scalar.pixels[i*4],&coverage.pixels[i*8],4);
    auto* distance=gpu.tex(scalar);
    auto pixels=[&](IDirect3DTexture9* image){
        IDirect3DSurface9 *source{},*copy{};
        ok(image->GetSurfaceLevel(0,&source));
        ok(d->CreateOffscreenPlainSurface(size,size,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,&copy,nullptr));
        ok(d->GetRenderTargetData(source,copy));
        D3DLOCKED_RECT lock{};
        ok(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::vector<unsigned char> bytes(size*size*4);
        for(unsigned j=0;j<size;++j)
            std::memcpy(&bytes[j*size*4],static_cast<const char*>(lock.pBits)+j*lock.Pitch,size*4);
        ok(copy->UnlockRect());copy->Release();source->Release();
        return bytes;
    };
    const auto reference=pixels(merged);
    assert(surface.SupportsScalarMask(d));
    ok(d->BeginScene());
    auto* compact=surface.Build(d,current,distance,nearZ,farZ,0,span);
    ok(d->EndScene());assert(compact==merged&&pixels(compact)==reference);
#endif
    WaterHostResources resources{sizeof(WaterHostResources),merged,nullptr,mask};
    const water::SurfaceFog fog{20,200,5};
    auto legacy=compositeInput(d,11,resources,current,fog,0);
    assert(legacy.size==sizeof(WaterHostResources)&&!legacy.opaque&&!legacy.fog.valid());
    auto previous=compositeInput(d,12,resources,current,fog,0);
    assert(previous.size==sizeof(WaterHostFogResources)&&!previous.opaque&&previous.fog.valid());
    auto latest=compositeInput(d,kWaterLiquidABI,resources,current,fog,0);
    assert(latest.opaque==current&&latest.fog.valid()&&latest.size==sizeof(WaterHostSurfaceResources));
    for(unsigned bit:{0u,4u}){
        IDirect3DTexture9* diffuse=current;
        auto oldCore=compositeInput(d,13,resources,current,fog,bit,&diffuse);
        assert(oldCore.size==sizeof(WaterHostSurfaceResources)&&oldCore.opaque==current&&!diffuse);
        auto receiver=compositeInput(d,kWaterLiquidABI,resources,current,fog,bit,&diffuse);
        assert(receiver.size==sizeof(WaterHostLightingResources)&&receiver.opaque==current);
        assert(diffuse==(bit?resources.nativeWater:current));
    }
    assert(compositeInput(d,kWaterLiquidABI,resources,current,{},4).opaque==current);
    resources.nativeWater=nullptr;
    assert(!compositeInput(d,kWaterLiquidABI,resources,current,{},0).opaque);
    constexpr DWORD native=0xff10090a;
    IDirect3DSurface9 *target{},*staging{};
    ok(d->CreateRenderTarget(size,size,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
    ok(d->CreateOffscreenPlainSurface(size,size,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&staging,nullptr));
    ok(d->SetRenderTarget(0,target));ok(d->SetPixelShaderConstantF(0,c[0].data(),unsigned(c.size())));
    ok(d->SetPixelShader(gpu.shader(dir+"/ps_water.bin")));
    gpu.bind(0,merged);gpu.bind(5,blue);gpu.bind(13,openHit);
    for(auto* comparison:{before,latest.opaque}){
        gpu.bind(1,comparison);
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,native,1,0));gpu.draw(size,size);
        ok(d->GetRenderTargetData(target,staging));
        D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        auto drawn=[&](unsigned i,unsigned j){
            DWORD value;
            std::memcpy(&value,static_cast<char*>(lock.pBits)+j*lock.Pitch+i*4,4);
            return value!=native;
        };
        assert(drawn(1,1)==(comparison==before));   // Dry actor.
        assert(drawn(3,1)==(comparison==before));   // Actor in front of water.
        assert(drawn(2,1)&&drawn(4,1)&&drawn(11,11)); // Actor behind, shoreline and tile join.
        ok(staging->UnlockRect());
    }
    target->Release();staging->Release();
    std::puts("INDOOR_WATER_PASS indoor reflection, four composites, late models, shoreline, tile joins, liquid ABI");
}
