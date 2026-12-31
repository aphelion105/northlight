// Fault the linked client's real publication path without threads or a Vulkan device.
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "moon_cloud_field.h"

namespace {
using namespace std::chrono_literals;
struct Clock {
    using time_point=std::chrono::steady_clock::time_point;
    static inline time_point time{};
    static time_point now(){return time;}
};
struct Vec3 {float x=0,y=0,z=0;};
constexpr unsigned layers=14,probePlanes=4;
constexpr float spacing=8,geometryStep=64;
using Texel=std::array<float,4>;
struct VisibilityAtlas {unsigned width=1,height=1;std::array<unsigned,1> texels{};};
namespace NorthlightGI {
struct BVH {};
struct PreparedLighting {};
struct DetailProbeVolume {
    static constexpr unsigned Width=1,Height=1;
    std::array<unsigned,1> pixels{};
    std::array<float,8> window(float weight)const{return {weight};}
};
}
namespace NorthlightProbeTexels {
bool same(const Texel* a,const Texel* b,size_t count){return !std::memcmp(a,b,count*sizeof(Texel));}
}
#include "linked_probe_types.inc"

namespace GxEffects {
enum class Format {RGBA16F,RGBA32F};
struct Texture {bool live=false;float revision=0;};
uint64_t generation=1;
uint64_t DeviceGeneration(){return generation;}
struct Device {
    Texture images[32]{};
    unsigned creates=0,live=0,failAt=0;
    Texture* CreateFilled(unsigned,unsigned,unsigned,Format format,const void* const* bytes){
        if(++creates==failAt)return nullptr;
        assert(creates<=32);
        auto& image=images[creates-1];image.live=true;++live;
        if(format==Format::RGBA32F)image.revision=static_cast<const Texel*>(*bytes)->front();
        return &image;
    }
    void Destroy(Texture* image){
        if(!image)return;
        assert(image->live&&live);image->live=false;--live;
    }
};
}
namespace NorthlightVulkan {
struct ProbeActorPacket {};
struct ProbeCascade {
    GxEffects::Texture* atlas;
    float origin[3];
    GxEffects::Texture* previous;
    float previousOrigin[3],fade;
    GxEffects::Texture *visibility,*previousVisibility,*detail=nullptr;
    float detailWindow[8]{};
};
}
struct Settings {bool gi=true,giDynamicProbes=false;unsigned captureBudgetMiB=1;};
namespace NorthlightJobs {int hostWorkerBudget(Settings){return 1;}}
std::shared_ptr<const NorthlightVulkan::ProbeActorPacket> CaptureProbeActors(size_t){assert(false);return {};}

struct Future {
    std::optional<Bank> value;
    bool failed=false;
    bool valid()const{return value.has_value();}
    std::future_status wait_for(std::chrono::seconds wait)const{
        assert(valid()&&wait==0s);return std::future_status::ready;
    }
    Bank get(){
        auto bank=std::move(value.value());value.reset();
        if(failed)throw std::runtime_error("Worker fault");
        return bank;
    }
};
enum class Fault {None,Launch,Worker,Upload};
enum Layer {Solve,SolveCoarse};
struct Fixture {
    GxEffects::Device device;
    std::shared_ptr<const NorthlightGI::DetailProbeVolume> detail;
    NorthlightVulkan::ProbeCascade visible{};
    unsigned starts=0;
    Fault fault=Fault::None;
    template<class... Args>
    Future launch(std::launch policy,Layer,const Region& region,Args&&...){
        assert(policy==std::launch::async);++starts;
        const auto failure=std::exchange(fault,Fault::None);
        if(failure==Fault::Launch)throw std::runtime_error("Launch fault");
        if(failure==Fault::Upload)device.failAt=device.creates+2; // After visibility, before radiance.
        Bank result;result.region=region;result.detail=detail;
        result.visibility=std::make_shared<VisibilityAtlas>();
        result.texels=std::make_shared<std::vector<Texel>>(1,Texel{float(region.pointRevision)});
        return {std::move(result),failure==Fault::Worker};
    }
#include "linked_probe_driver.inc"
    GxEffects::Texture* tick(bool coarse,unsigned revision,int x=0){
        Region request;request.map="Fixture";request.pointRevision=revision;request.horizontal=20;request.cell[0]=x;
        if(coarse){
            Bank local;local.region=request;local.source=std::make_shared<StaticProbeSource>();
            request.step=32;
            visible=UpdateCoarse(device,request,local,Clock::now());
        }else{
            acquire(device,request);
            visible=nearCascade.covers(request)?nearCascade.view(device,Clock::now()):NorthlightVulkan::ProbeCascade{};
        }
        return visible.atlas;
    }
    ~Fixture(){
        nearCascade.releaseTextures(device);coarseCascade.releaseTextures(device);
        assert(!device.live);
    }
};

bool recovery(bool coarse,Fault failure,bool supersede){
    Fixture f;f.fault=failure;
    auto* image=f.tick(coarse,1);
    if(failure!=Fault::Launch)image=f.tick(coarse,1);
    bool held=!image&&f.starts==1&&!f.device.live;
    const auto creates=f.device.creates;
    Clock::time+=1ms;
    for(unsigned i=0;i<5;++i)held&=!f.tick(coarse,1)&&f.starts==1&&f.device.creates==creates;
    if(!supersede)Clock::time+=10s;
    const unsigned revision=supersede?2:1;
    f.tick(coarse,revision);image=f.tick(coarse,revision);
    const unsigned expected=failure==Fault::Upload&&!supersede?1:2;
    const bool recovered=image&&image->revision==revision&&f.starts==expected&&f.device.live==2;
    Clock::time+=10s;
    const bool steady=f.tick(coarse,revision)==image&&f.starts==expected;
    std::printf("Linked probes coarse=%d fault=%d superseded=%d bounded=%d recovered=%d steady=%d\n",
                coarse,int(failure),supersede,held,recovered,steady);
    return held&&recovered&&steady;
}

bool replace(bool coarse){
    Fixture f;
    f.tick(coarse,1);auto* prior=f.tick(coarse,1);
    assert(prior&&prior->revision==1);
    Clock::time+=1s;
    f.fault=Fault::Upload;
    f.tick(coarse,2);
    const bool retained=f.tick(coarse,2)==prior&&prior->live&&f.device.live==2;
    Clock::time+=10s;
    auto* next=f.tick(coarse,2);
    return retained&&next&&next->revision==2&&f.starts==2;
}

bool moved(bool coarse){
    // Same radiance and almost full overlap, but a different requested window.
    Fixture f;f.fault=Fault::Upload;
    f.tick(coarse,1);f.tick(coarse,1);
    Clock::time+=1ms;
    f.tick(coarse,1,1);auto* image=f.tick(coarse,1,1);
    const auto& resident=coarse?f.coarseCascade:f.nearCascade;
    return image&&f.starts==2&&resident.bank.region.cell[0]==1;
}

bool detailRetry(){
    Fixture f;f.detail=std::make_shared<NorthlightGI::DetailProbeVolume>();
    f.tick(false,1);f.tick(false,1);
    auto* old=f.visible.detail;
    assert(old&&old->live);
    Clock::time+=1s;
    f.detail=std::make_shared<NorthlightGI::DetailProbeVolume>();
    f.device.failAt=f.device.creates+3;
    f.tick(false,2);auto* atlas=f.tick(false,2);
    const auto published=f.nearCascade.publishedAt;
    bool neutral=atlas&&atlas->revision==2&&!old->live&&!f.visible.detail;
    Clock::time+=1ms;
    for(unsigned i=0;i<5;++i)neutral&=f.tick(false,2)==atlas&&!f.visible.detail&&f.device.creates==f.device.failAt;
    Clock::time+=1s;
    f.tick(false,2);
    auto* restored=f.visible.detail;
    const bool recovered=restored&&f.visible.detailWindow[0]==0&&f.nearCascade.publishedAt==published&&
        f.starts==2&&f.device.creates==f.device.failAt+1;
    // Republishing another bank with the same detail volume preserves its fade.
    Clock::time+=100ms;
    f.tick(false,3);f.tick(false,3);
    const bool reused=restored&&f.visible.detail==restored&&f.visible.detailWindow[0]>0&&f.visible.detailWindow[0]<1;
    std::printf("Linked probe detail neutral=%d recovered=%d reused=%d\n",neutral,recovered,reused);
    return neutral&&recovered&&reused;
}

bool resetRetry(bool coarse,bool newDevice){
    Fixture f;
    f.tick(coarse,1);assert(f.tick(coarse,1));
    auto reset=[&]{
        if(coarse)f.coarseCascade.releaseTextures(f.device);
        else ++GxEffects::generation;
    };
    reset();f.device.failAt=f.device.creates+2;
    bool held=!f.tick(coarse,1)&&!f.device.live;
    Clock::time+=1ms;
    for(unsigned i=0;i<5;++i)held&=!f.tick(coarse,1)&&f.device.creates==f.device.failAt;
    if(newDevice)reset();else Clock::time+=1s;
    const bool recovered=f.tick(coarse,1)&&f.device.creates==f.device.failAt+2&&f.starts==1;
    std::printf("Linked probe reset coarse=%d newDevice=%d bounded=%d recovered=%d\n",coarse,newDevice,held,recovered);
    return held&&recovered;
}

bool freshDetail(bool newDevice){
    Fixture f;f.detail=std::make_shared<NorthlightGI::DetailProbeVolume>();f.device.failAt=3;
    f.tick(false,1);f.tick(false,1);
    if(f.visible.detail)return false;
    Clock::time+=500ms; // The base fade is settled before the detail retry.
    if(newDevice){++GxEffects::generation;f.tick(false,1);}
    else{
        f.detail=std::make_shared<NorthlightGI::DetailProbeVolume>();
        f.tick(false,2);f.tick(false,2);
    }
    return f.visible.detail&&f.device.creates==6;
}

bool resetPending(){
    Fixture f;f.fault=Fault::Upload;
    f.tick(false,1);f.tick(false,1);
    ++GxEffects::generation;
    return f.tick(false,1)&&f.starts==1&&f.device.live==2;
}
}

bool linkedProbeCases(){
    bool passed=detailRetry();
    passed&=resetPending();
    passed&=freshDetail(false);
    passed&=freshDetail(true);
    for(bool coarse:{false,true}){
        for(auto failure:{Fault::Launch,Fault::Worker,Fault::Upload})
            for(bool supersede:{false,true})passed&=recovery(coarse,failure,supersede);
        passed&=replace(coarse);
        passed&=moved(coarse);
        passed&=resetRetry(coarse,false);
        passed&=resetRetry(coarse,true);
    }
    return passed;
}
