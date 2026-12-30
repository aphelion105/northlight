// Compare the actual D3D11 uploads with an independent, always-full CPU mirror.
// The optional benchmark includes publication and submission but excludes the
// worker's comparison, input construction, CPU reference and staging readback.
#include <chrono>

namespace probeUpdates {
using Atlas=nl11::ProbeTextures;
using Layers=Atlas::Layers;
using Delta=Atlas::Delta;
using Clock=std::chrono::steady_clock;
constexpr unsigned n=22,slots=n*n*n; // 20 x 20 x 14 Quality grid with wrapping margins.
constexpr uint64_t fullBytes=uint64_t(slots)*Atlas::Levels*(3+6+1+3)*sizeof(Atlas::Texel);

struct Reference {
    NorthlightProbeBlend::Mirror history[Atlas::Levels];
    NorthlightProbeActivation activation[Atlas::Levels];
    ComPtr<ID3D11Texture2D> staging[Atlas::Channels+1];

    void verify(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const Atlas &gpu,
                const Layers &banks,const std::string &map,float now) {
        for(unsigned level=0;level<Atlas::Levels;++level) {
            history[level].begin(map,slots);
            activation[level].begin(map,slots);
            history[level].publish(banks[level],now);
        }
        for(unsigned i=0;i<=Atlas::Channels;++i) {
            const auto shape=i==Atlas::Channels?NorthlightGI::probePreviousSize(n,Atlas::Levels):
                                                  NorthlightGI::probeChannelSize(n,i,Atlas::Levels);
            D3D11_TEXTURE2D_DESC desc{};
            gpu.textures[i]->GetDesc(&desc);
            check(desc.Width==shape.width&&desc.Height==shape.height&&desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT,
                  "Probe texture dimensions or format");
            ComPtr<ID3D11Resource> sampled;
            gpu.maps[i]->GetResource(&sampled);
            check(sampled.Get()==gpu.textures[i].Get(),"Probe view does not expose the published texture");
            if(!staging[i]) {
                desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging[i])),"Probe staging texture");
            }
            ctx->CopyResource(staging[i].Get(),sampled.Get());
            const size_t pitch=shape.width*sizeof(Atlas::Texel);
            std::vector<Atlas::Texel> expected(shape.width*shape.height);
            for(unsigned level=0;level<Atlas::Levels;++level) {
                const NorthlightProbeUpload::Layer layer{banks[level],history[level],activation[level]};
                layer.pack(i,expected.data()+level*expected.size()/Atlas::Levels,pitch,n,now);
            }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(SUCCEEDED(ctx->Map(staging[i].Get(),0,D3D11_MAP_READ,0,&mapped)),"Probe staging readback");
            unsigned y=0;
            for(;y<shape.height;++y) {
                const auto *actual=static_cast<const unsigned char*>(mapped.pData)+y*mapped.RowPitch;
                if(std::memcmp(actual,expected.data()+y*shape.width,pitch))break;
            }
            ctx->Unmap(staging[i].Get(),0);
            if(y!=shape.height) {
                std::printf("Probe mismatch serial=%llu channel=%u row=%u\n",(unsigned long long)gpu.serial,i,y);
                check(false,"D3D11 probe upload differs from full publication");
            }
        }
    }
};

static void finish(ID3D11DeviceContext1 *ctx,ID3D11Query *event) {
    ctx->End(event);
    ctx->Flush();
    const auto deadline=GetTickCount64()+10000;
    HRESULT hr;
    while((hr=ctx->GetData(event,nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE&&GetTickCount64()<deadline)
        YieldProcessor();
    check(hr==S_OK,"Probe upload completion event");
}

static void change(NorthlightGI::ProbeAtlasEntry &entry,float value) {
    for(auto &sh:entry.probe.sh) {
        sh={value,-value,value+.25f};
        value+=.5f;
    }
    for(auto &moment:entry.probe.moments) {
        moment.mean=value;moment.meanSquare=value*value;
        value+=.125f;
    }
}

static void test(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,bool bench) {
    Atlas gpu;
    Reference reference;
    Layers banks;
    for(unsigned level=0;level<Atlas::Levels;++level) {
        banks[level].resize(slots);
        for(unsigned i=0;i<slots;++i) {
            auto &entry=banks[level][i];
            entry.key={int(i%n),int(i/n%n),int(i/(n*n))+int(level*n)};
            entry.occupied=entry.probe.valid=true;
            change(entry,float(level*slots+i));
        }
    }
    ComPtr<ID3D11Query> event;
    if(bench) {
        const D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
        check(SUCCEEDED(dev->CreateQuery(&desc,&event)),"Probe upload completion query");
    }
    struct Work {unsigned calls;uint64_t bytes;double submit,available;};
    auto publish=[&](const std::string &map,const Delta &delta,bool timed=false) {
        const auto serial=gpu.serial;
        const bool sameLayout=serial&&gpu.uploadedMap==map&&gpu.atlasSize==n;
        ID3D11ShaderResourceView* before[Atlas::Channels+1];
        for(unsigned i=0;i<=Atlas::Channels;++i)before[i]=gpu.maps[i].Get();
        const auto calls=gpu.updateCalls;
        const auto bytes=gpu.updateBytes;
        const float now=10.f+float(serial)*.05f; // Republish during the 300 ms blend.
        const bool patch=delta.matches(serial)&&gpu.uploadedMap==map;
        auto input=banks;
        const auto start=timed?Clock::now():Clock::time_point{};
        const bool success=gpu.upload(dev,map,n,std::move(input),now,delta);
        const auto submitted=timed?Clock::now():start;
        if(timed)finish(ctx,event.Get());
        const auto ready=timed?Clock::now():start;
        check(success&&gpu.serial==serial+1&&gpu.uploadedMap==map,"Probe publication identity");
        const bool reuse=sameLayout&&(!delta.baseSerial||patch);
        for(unsigned i=0;i<=Atlas::Channels;++i)
            check((before[i]==gpu.maps[i].Get())==reuse,"Stale base, changed map or dense probe texture reuse");
        using Us=std::chrono::duration<double,std::micro>;
        const Work work{gpu.updateCalls-calls,gpu.updateBytes-bytes,Us(submitted-start).count(),Us(ready-start).count()};
        if(!patch)check(work.bytes==fullBytes&&work.calls==(Atlas::Channels+1)*Atlas::Levels,"Full probe repack");
        else if(delta.empty())check(!work.bytes&&!work.calls,"Unchanged probes submitted GPU work");
        else check(work.calls&&work.bytes,"Dirty probes were not uploaded");
        reference.verify(dev,ctx,gpu,banks,map,now);
        return work;
    };
    const std::string map="Atlas A";
    publish(map,{});
    Delta delta;
    gpu.compare(delta,map,banks);
    check(delta.matches(gpu.serial)&&delta.empty(),"Unchanged probe delta");
    publish(map,delta);

    struct Pattern {const char *name;unsigned level,first,stride,count;};
    const Pattern patterns[]={
        {"adjacent2",0,n*n+2,1,2},{"adjacent3",1,n+3,1,3},{"adjacent16",0,slots-16,1,16},
        {"rowBoundary",1,n*n-1,1,3},{"scattered3",0,1,n*n+n+1,3},
        {"scattered5",1,2,n*n+n+1,5},{"scattered6",0,2,n*n+n+1,6},
        {"scattered16",1,2,n*n+n+1,16},{"scattered17",0,1,n*n+n+1,17},
        {"dense",0,0,1,slots}
    };
    for(const auto &p:patterns) {
        constexpr unsigned warm=5,samples=61;
        double submit[samples]{},available[samples]{};
        Work steady{};
        for(unsigned run=0;run<(bench?warm+samples:2);++run) {
            for(unsigned j=0;j<p.count;++j)
                change(banks[p.level][p.first+j*p.stride],float(30000+gpu.serial*32+j));
            gpu.compare(delta,map,banks);
            const bool sparse=p.count<=slots/4;
            check(delta.matches(gpu.serial)==sparse&&(!sparse||
                  (delta.slots[p.level].size()==p.count&&delta.slots[1-p.level].empty())),"Probe dirty set");
            const auto work=publish(map,delta,bench);
            if(sparse&&run){
                const unsigned runs=p.stride==1?(p.first%n+p.count+n-1)/n:p.count;
                // The repeated publication also changes the previous SH.
                // Keys stay fixed. All twelve affected planes must be exact.
                if(runs<=16)check(work.bytes==uint64_t(p.count)*12*sizeof(Atlas::Texel)&&work.calls==12*runs,
                                  "Probe rows were fragmented or uploaded a full layer");
                else check(work.calls==5&&work.bytes==uint64_t(slots)*12*sizeof(Atlas::Texel),
                           "Fragmented probe patches must use the bounded full layer fallback");
            }
            if(run<warm)continue;
            if(run==warm)steady=work;
            check(work.calls==steady.calls&&work.bytes==steady.bytes,"Unstable probe upload work");
            submit[run-warm]=work.submit;available[run-warm]=work.available;
        }
        if(bench) {
            std::sort(submit,submit+samples);std::sort(available,available+samples);
            constexpr unsigned median=samples/2,p95=(samples*95+99)/100-1;
            std::printf("D3D11_PROBE_UPDATES pattern=%s dirty=%u calls=%u bytes=%llu samples=%u submitUsP50=%.3f submitUsP95=%.3f availableUsP50=%.3f availableUsP95=%.3f\n",
                        p.name,p.count,steady.calls,(unsigned long long)steady.bytes,samples,
                        submit[median],submit[p95],available[median],available[p95]);
        }
    }
    // Missing and invalid keys have distinct activation values, even in one run.
    banks[1][0].occupied=false;
    banks[1][1].probe.valid=false;
    banks[1][2].key.z=-13;
    banks[0].back().probe.moments[5].mean=-0.f;
    gpu.compare(delta,map,banks);
    check(delta.matches(gpu.serial)&&delta.keys,"Probe invalidation delta");
    publish(map,delta);

    // A worker compared against a skipped publication. Its single coarse edit
    // cannot describe the fine change absent from the GPU's older base.
    banks[1][0].occupied=banks[1][1].probe.valid=true;
    change(banks[0][1],-100.f);
    const auto skipped=banks;
    change(banks[1].back(),-200.f);
    delta.compare(gpu.serial+1,map,skipped[0],&skipped[1],map,banks[0],&banks[1]);
    check(delta.baseSerial==gpu.serial+1&&delta.slots[0].empty()&&delta.slots[1].size()==1,"Skipped probe base");
    publish(map,delta);
    // Same serial, wrong map. Even unchanged keys need fresh activation times.
    change(banks[0][2],-300.f);
    gpu.compare(delta,map,banks);
    check(delta.matches(gpu.serial),"Probe serial before map change");
    publish("Atlas B",delta);
    publish(map,{});
    // Detail failure must clear the prior view and allow an unchanged retry.
    using Detail=Atlas::Detail;
    const NorthlightGI::ProbeGridKey key{};
    auto oldDetail=std::make_shared<Detail>(key,1,key);
    auto nextDetail=std::make_shared<Detail>(key,2,key);
    check(gpu.uploadDetail(dev,oldDetail,2)&&gpu.maps[Atlas::Channels+1],"Initial detail view");
    auto* const initial=gpu.maps[Atlas::Channels+1].Get();
    check(gpu.uploadDetail(dev,oldDetail,3)&&gpu.maps[Atlas::Channels+1].Get()==initial&&
          gpu.detailWindow[3]==2,"Unchanged detail must keep its activation time");
    nextDetail->pixels.pop_back();
    check(!gpu.uploadDetail(dev,nextDetail,4)&&!gpu.maps[Atlas::Channels+1]&&gpu.lastDetail.expired(),
          "Rejected detail exposed the preceding view");
    nextDetail->pixels.emplace_back();
    check(gpu.uploadDetail(dev,nextDetail,5)&&gpu.maps[Atlas::Channels+1]&&gpu.detailWindow[3]==5,
          "Detail retry failed");
    check(gpu.uploadDetail(dev,{},6)&&!gpu.maps[Atlas::Channels+1],"Empty detail must clear the view");
    std::puts("D3D11 probe updates matched all channels and previous history on both layers.");
}
} // namespace probeUpdates
