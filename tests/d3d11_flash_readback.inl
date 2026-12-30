// Compare the CPU peak search and the optional GPU reduction on a 64x64
// angular lightning capture. Include each same-frame wait in the totals.
#include <chrono>

namespace flashReadback {
using namespace NorthlightAuroraAngular;
using Sample=NorthlightParticleLights::Sample;
constexpr UINT n=FlashReduction::Size, faces=FlashReduction::Faces;
struct Read {
    double submit=0, map[6]{}, scan=0, total=0;
    Sample sample{};
};

enum Route { Original, PeakOnly, Reduced, Routes };
using Clock=std::chrono::steady_clock;
static Read measure(ID3D11DeviceContext1 *ctx,AngularSky::Group &group,FlashReduction &gpu,
                    ID3DDeviceContextState *state,Route route) {
    auto us=[](auto a,auto b){return std::chrono::duration<double,std::micro>(b-a).count();};
    Read r;
    const auto start=Clock::now();
    if(route==Reduced)check(gpu.submit(ctx,state,group.image.view.GetAddressOf(),1),"Flash dispatch");
    else ctx->CopyResource(group.staging.Get(),group.image.texture.Get());
    r.submit=us(start,Clock::now());
    Accumulator reference;
    FlashPeak peak;
    const unsigned maps=route==Original?6:route==PeakOnly?faces:1;
    ID3D11Resource *src=group.staging.Get();
    if(route==Reduced)src=gpu.staging.Get();
    for(unsigned i=0;i<maps;++i) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const auto before=Clock::now();
        check(SUCCEEDED(ctx->Map(src,i,D3D11_MAP_READ,0,&mapped)),"Synchronous lightning map");
        const auto after=Clock::now();
        r.map[i]=us(before,after);
        const auto *pixels=static_cast<const std::uint16_t*>(mapped.pData);
        if(route==Original)reference.addFace(i,pixels,n,mapped.RowPitch,&r.sample);
        else if(route==PeakOnly)peak.addFace(i,pixels,n,mapped.RowPitch);
        else r.sample=FlashReduction::finish(static_cast<const FlashReduction::Peak*>(mapped.pData));
        r.scan+=us(after,Clock::now());
        ctx->Unmap(src,i);
    }
    if(route==PeakOnly)r.sample=peak.sample;
    r.total=us(start,Clock::now());
    return r;
}

static void report(const char *scene,Route route,const std::vector<Read> &runs) {
    auto quantile=[&](auto field,unsigned pct=50) {
        std::vector<double> sorted;
        for(const auto &r:runs)sorted.push_back(field(r));
        std::sort(sorted.begin(),sorted.end());
        return sorted[(sorted.size()*pct-1)/100];
    };
    const char *names[]={"original","peak","reduced"};
    auto total=[](const Read &r){return r.total;};
    std::printf("Flash readback %s %s n=%zu us submit=%.2f map=",scene,names[route],runs.size(),
                quantile([](const Read &r){return r.submit;}));
    for(unsigned i=0;i<6;++i)std::printf("%s%.2f",i?",":"",quantile([i](const Read &r){return r.map[i];}));
    std::printf(" scan=%.2f p50=%.2f p95=%.2f p99=%.2f\n",quantile([](const Read &r){return r.scan;}),
                quantile(total),quantile(total,95),quantile(total,99));
}

// Distinct faces, bit patterns and peaks in each UAV range. A full batch
// must survive a single map and leave the caller's compute state intact.
static void testBatch(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,FlashReduction &gpu,ID3DDeviceContextState *state) {
    constexpr unsigned count=FlashReduction::Limit;
    AngularSky::Cube input[count];
    ID3D11ShaderResourceView *views[count]{};
    for(unsigned i=0;i<count;++i) {
        check(input[i].create(dev,n),"Flash batch input");
        views[i]=input[i].view.Get();
    }
    check(!gpu.submit(ctx,state,views,count+1) && !gpu.submit(ctx,nullptr,views,1),"Flash batch limits");
    ctx->CSSetShader(gpu.shader.Get(),nullptr,0);
    ctx->CSSetShaderResources(0,1,views);
    unsigned seed=0x9ca34u;
    std::vector<std::uint16_t> texels(n*n*4);
    for(unsigned round=0;round<6;++round) {
        Sample reference[count]{};
        for(unsigned i=0;i<count;++i) {
            Accumulator original;
            for(unsigned face=0;face<6;++face) {
                for(auto &h:texels) {
                    seed=seed*1664525u+1013904223u;
                    h=std::uint16_t(seed>>16);
                    if(h<0x7c00u)h&=0x3fffu;
                }
                if(face==(i+round)%6) {
                    // One texel on the valid side of each horizon. Face 5
                    // must lose even with an arbitrarily high peak.
                    auto *p=texels.data()+4*((face==2?32:31)*n+(face==1?32:31));
                    p[0]=0x4e00;p[1]=std::uint16_t(0x0400u+i);p[2]=0x0001;
                }
                ctx->UpdateSubresource(input[i].texture.Get(),face,nullptr,texels.data(),n*8,0);
                original.addFace(face,texels.data(),n,n*8,&reference[i]);
            }
        }
        check(gpu.submit(ctx,state,views,count),"Batched flash dispatch");
        ComPtr<ID3D11ComputeShader> shader;
        ComPtr<ID3D11ShaderResourceView> source;
        ctx->CSGetShader(&shader,nullptr,nullptr);
        ctx->CSGetShaderResources(0,1,&source);
        check(source.Get()==views[0] && shader.Get()==gpu.shader.Get(),"Flash restores native compute bindings");
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(gpu.staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Flash batch map");
        const auto *peaks=static_cast<const FlashReduction::Peak*>(mapped.pData);
        bool match=true;
        for(unsigned i=0;i<count;++i) {
            const auto result=FlashReduction::finish(peaks+i*faces);
            match&=std::memcmp(&reference[i],&result,sizeof result)==0;
        }
        ctx->Unmap(gpu.staging.Get(),0);
        check(match,"Flash batch preserves peak colour, direction and order");
    }
    ctx->ClearState();
}

static void test(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,bool bench) {
    ctx->ClearState();
    AngularSky::Group group;
    AngularSky::Cube input;
    check(input.create(dev,n)&&group.image.create(dev,n),"Flash source arrays");
    D3D11_TEXTURE2D_DESC desc{};
    group.image.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&group.staging)),"Flash staging array");
    FlashReduction gpu;
    check(gpu.init(dev),"Flash peak compute shader and staging buffer");
    const auto level=dev->GetFeatureLevel();
    ComPtr<ID3DDeviceContextState> state;
    check(SUCCEEDED(dev->CreateDeviceContextState(0,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&state)),
          "Flash reduction private state");
    testBatch(dev,ctx,gpu,state.Get());
    for(unsigned scene=0;scene<3;++scene) {
        using Pixel=std::array<std::uint16_t,4>;
        std::vector<Pixel> data(n*n*6);
        if(scene==2)for(unsigned i=0;i<data.size();++i)
            data[i]={std::uint16_t(0x3000u+(i*137u)%0x1700u),0x3800,0x3c00,0x3c00};
        if(scene) {
            // A brighter texel on the wrong side of every horizon, an invalid
            // channel and tied, over-limit peaks within and between faces.
            for(unsigned i:{63u,4096u,8192u,16383u,20480u})data[i]={0x7bff,0,0,0};
            data[17]={0x7c00,0x4e00,0xbc00,0};
            data[19]={0x4e00,0x7e00,0,0};
            data[16410]={0x4000,0,0x4e00,0};
            data[16420]={0x4c80,0x4000,0,0};
        }
        for(unsigned face=0;face<6;++face)
            ctx->UpdateSubresource(input.texture.Get(),face,nullptr,data.data()+face*n*n,n*sizeof(Pixel),0);
        std::vector<Read> runs[Routes];
        // Forward and reverse order pair each route with both neighbours.
        const unsigned pairs=bench && scene?610:1;
        for(unsigned pair=0;pair<pairs;++pair) {
            Sample expected{};
            for(auto route:{Original,PeakOnly,Reduced,Reduced,PeakOnly,Original}) {
                ctx->CopyResource(group.image.texture.Get(),input.texture.Get());
                const auto value=measure(ctx,group,gpu,state.Get(),route);
                if(route==Original)expected=value.sample;
                check(!std::memcmp(&expected,&value.sample,sizeof expected),"Lightning readback parity");
                if(pair>=10)runs[route].push_back(value);
            }
            check(!scene?expected.brightest==0:expected.brightest==16 && expected.rgb[1]==16,
                  "Lightning upper hemisphere and peak order");
        }
        if(pairs>10)for(auto route:{Original,PeakOnly,Reduced})report(scene==1?"sparse":"dense",route,runs[route]);
    }
    std::puts("Lightning readback parity passed for dark, sparse and dense inputs.");
}
} // namespace flashReadback
