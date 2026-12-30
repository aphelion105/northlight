// Simulate the independent fence submission used by sky and aurora readbacks.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <optional>
#include <unordered_map>
#include <vector>
#include "aurora_state.h"
#include "../sky/aurora_angular_integrate.h"
#include "../sky/native_sky_flash_sample.h"
#include "../lights/particle_screen_samples.h"

namespace nlvk {
enum class Family { Sky, Lights };
struct CpuFamilyScope { explicit CpuFamilyScope(Family) {} };
struct FrameState {
    const char* map="A";
    struct {float px=1.f,py=1.f;} projection;
    float inverseView[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
};
struct AoSettings { bool skyParity=true;unsigned aurora=1;bool foreverCelestial=false;struct {bool on=true;} gi; };
}
namespace NorthlightDiagnostics { bool enabled(){return false;} }
static std::mutex hostLock;
static std::atomic<unsigned> presents{};
static uint64_t tick=0;
uint64_t GetTickCount64(){return tick;}
void logf(const char*,...){}

struct FakeQueue {
    VkDevice handle{};
    unsigned markers=0,waits=0,drains=0;
    bool failSubmit=false,complete=false,failReset=false;
    VkResult QueueSubmit(VkQueue,uint32_t count,const VkSubmitInfo*,VkFence fence){
        assert(!count&&fence);
        ++markers;
        return failSubmit?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
    }
    VkResult WaitForFences(VkDevice,uint32_t,const VkFence*,VkBool32,uint64_t timeout){
        ++waits;
        assert(timeout==0||complete);
        return complete?VK_SUCCESS:VK_TIMEOUT;
    }
    VkResult ResetFences(VkDevice,uint32_t,const VkFence*){
        return failReset?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
    }
    VkResult DeviceWaitIdle(VkDevice){++drains;return VK_SUCCESS;}
    void DestroyFence(VkDevice,VkFence,const VkAllocationCallbacks*){}
};
// Probe the mutex from another thread and interleave a second capture exactly
// as the first reduction starts. The nested poll still runs the real reducer.
static std::function<void()> duringIntegration;
static bool failReduction=false;
namespace NorthlightAuroraAngular {
template<class... Args> bool checkedIntegration(Args&&... args){
    if(duringIntegration){
        auto step=std::exchange(duringIntegration,{});
        std::thread([&]{
            std::unique_lock<std::mutex> g(hostLock,std::try_to_lock);
            if(!g)return;
            g.unlock();
            step();
        }).join();
    }
    const bool lit=integrateFaces(std::forward<Args>(args)...);
    if(lit&&std::exchange(failReduction,false))throw std::bad_alloc();
    return lit;
}
}
#define integrateFaces checkedIntegration
#include "sky_readbacks_subject.inc"
#undef integrateFaces

static auto cb=reinterpret_cast<VkCommandBuffer>(uintptr_t(10));
static auto queue=reinterpret_cast<VkQueue>(uintptr_t(20));
static auto other=reinterpret_cast<VkQueue>(uintptr_t(21));
void submit(Device& d,VkQueue q,VkResult result,bool contains){
    auto match=[&](VkCommandBuffer owner){return contains&&owner==cb;};
    skyReadbacksOnSubmit(&d,q,match,result);
}

bool markerFailure(){
    Device d;
    auto& flash=d.skyTextures.flashSlots[0];
    auto& vis=d.skyTextures.visReadback[0];
    auto& a=d.aurora.angular;
    flash.fence=1;vis.fence=2;a.fence=3;
    flash.recordedCb=vis.recordedCb=a.recordedCb=cb;
    submit(d,queue,VK_ERROR_OUT_OF_HOST_MEMORY,true);
    submit(d,queue,VK_SUCCESS,false);
    assert(!d.markers&&flash.recordedCb==cb&&vis.recordedCb==cb&&a.recordedCb==cb);
    d.failSubmit=true;
    submit(d,queue,VK_SUCCESS,true);
    assert(d.markers==3);
    if(!flash.pending()||!vis.pending()||!a.pending())return false;
    auroraRadianceForgetCommands(&d,0,1,&cb);
    assert(!skyReadbackReady(&d,flash)&&!skyReadbackReady(&d,vis)&&!auroraRadiancePoll(&d,{},{}));
    submit(d,other,VK_SUCCESS,true);
    assert(!d.waits&&d.markers==3);
    submit(d,queue,VK_SUCCESS,false);
    assert(d.markers==6);
    d.failSubmit=false;
    submit(d,queue,VK_SUCCESS,false);
    submit(d,queue,VK_SUCCESS,false);
    assert(d.markers==9);
    assert(!skyReadbackReady(&d,flash)&&!skyReadbackReady(&d,vis)&&!auroraRadiancePoll(&d,{},{}));
    assert(d.waits==3);
    d.complete=true;
    assert(!skyReadbackReady(&d,flash)&&!skyReadbackReady(&d,vis)&&!auroraRadiancePoll(&d,{},{}));
    return !flash.pending()&&!vis.pending()&&!a.pending()&&!d.drains;
}

bool teardown(bool fail){
    Device d;
    auto& flash=d.skyTextures.flashSlots[0];
    auto& a=d.aurora.angular;
    flash.fence=1;a.fence=2;
    flash.recordedCb=a.recordedCb=cb;
    d.failSubmit=fail;
    submit(d,queue,VK_SUCCESS,true);
    d.complete=!fail;
    drainSkyReadbacks(&d);
    assert(!flash.pending()&&!a.pending());
    skyFreeReadbackFence(&d,flash);
    skyFreeReadbackFence(&d,a);
    return fail?d.drains==1&&!d.waits:!d.drains&&d.waits==2;
}

void resetAndDiscard(){
    Device d;
    auto& a=d.aurora.angular;
    a.fence=1;
    capture(d,{},cb,7);
    auroraRadianceForgetCommands(&d,7,0,nullptr);
    submit(d,queue,VK_SUCCESS,true);
    assert(!d.markers&&!a.recordedCb&&!a.pending());
    capture(d,{},cb,8);
    submit(d,queue,VK_SUCCESS,true);
    assert(!a.recordedPool&&!a.recordedCb);
    d.complete=d.failReset=true;
    assert(!skyReadbackReady(&d,a)&&a.pending());
    d.failReset=false;
    assert(skyReadbackReady(&d,a)&&!a.pending()&&!skyReadbackReady(&d,a));
}

bool angularAge(unsigned delay,unsigned cycle){
    Device d;
    auto& a=d.aurora.angular;
    std::vector<uint16_t> cube(6*a.Size*a.Size*4,0x3c00);
    a.stagingMapped=cube.data();a.fence=1;
    d.aurora.angularEnabled=true;
    tick=100;
    assert(!auroraRadiancePoll(&d,{},{}));
    capture(d,{},cb,7);
    submit(d,queue,VK_SUCCESS,true);
    if(cycle==1)assert(!auroraRadiancePoll(&d,{},{true,0}));
    if(cycle==2)assert(!auroraRadiancePoll(&d,{},{true,2}));
    if(cycle==3)assert(!auroraRadiancePoll(&d,{"B"},{}));
    if(cycle==4)assert(!auroraRadiancePoll(&d,{},{true,1,true}));
    d.complete=true;
    tick+=delay;
    auto snapshot=auroraRadiancePoll(&d,{},{});
    if(cycle||delay>=1500)return !snapshot&&!a.revision;
    assert(snapshot&&a.revision==1);
    tick=1600;
    return !auroraRadiancePoll(&d,{},{});
}

enum class During {Overwrite,Publish,Black,MapCycle,Expire,OtherDevice};
bool angularSplit(During mode){
    Device d,peer;
    constexpr auto N=nlvk::aurora::AngularCapture::Size;
    std::vector<uint16_t> cube(6*N*N*4,0x3c00);
    auto initialize=[&](Device& dev){
        {
            std::lock_guard<std::mutex> g(hostLock);
            dev.aurora.angular.stagingMapped=cube.data();dev.aurora.angular.fence=1;
            dev.complete=true;dev.aurora.angularEnabled=true;
        }
        assert(!auroraRadiancePoll(&dev,{},{}));
    };
    auto record=[&](Device& dev){
        {std::lock_guard<std::mutex> g(hostLock);capture(dev,{},cb,7);}
        submit(dev,queue,VK_SUCCESS,true);
    };
    tick=100;initialize(d);record(d);
    bool unlocked=false;
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> newer;
    duringIntegration=[&]{
        unlocked=true;
        {
            std::lock_guard<std::mutex> g(hostLock);
            tick=mode==During::Expire?1600:350;
            std::fill(cube.begin(),cube.end(),mode==During::Black?0:0x4000);
        }
        if(mode==During::MapCycle){
            assert(!auroraRadiancePoll(&d,{"B"},{}));
            assert(!auroraRadiancePoll(&d,{},{}));
        }else if(mode==During::Publish||mode==During::Black||mode==During::OtherDevice){
            auto& target=mode==During::OtherDevice?peer:d;
            if(&target==&peer)initialize(peer);
            record(target);
            newer=auroraRadiancePoll(&target,{},{});
        }
    };
    auto snapshot=auroraRadiancePoll(&d,{},{});
    duringIntegration={};
    std::lock_guard<std::mutex> g(hostLock);
    if(!unlocked||snapshot!=d.aurora.giSource)return false;
    if(mode==During::Publish)return snapshot&&snapshot==newer&&snapshot->radiance[0][0]==2.f&&
        d.aurora.angular.revision==1&&d.aurora.angular.sampledMs==350;
    if(mode==During::OtherDevice&&(!newer||newer!=peer.aurora.giSource||newer->radiance[0][0]!=2.f))return false;
    if(mode==During::Overwrite||mode==During::OtherDevice)
        return snapshot&&snapshot->radiance[0][0]==1.f&&d.aurora.angular.sampledMs==100;
    return !snapshot&&!d.aurora.angular.revision&&!d.aurora.angular.sampledMs;
}

bool angularAllocationRecovery(){
    Device d;
    auto& a=d.aurora.angular;
    std::vector<uint16_t> cube(6*a.Size*a.Size*4,0x3c00);
    a.stagingMapped=cube.data();a.fence=1;
    d.aurora.angularEnabled=true;d.complete=true;
    tick=100;
    assert(!auroraRadiancePoll(&d,{},{}));
    auto poll=[&]{
        capture(d,{},cb,7);
        submit(d,queue,VK_SUCCESS,true);
        return auroraRadiancePoll(&d,{},{});
    };
    assert(poll()&&a.revision==1);
    tick+=250;failReduction=true;
    try{if(poll())return false;}catch(const std::bad_alloc&){return false;}
    if(failReduction||a.pending()||a.sampledMs||a.revision!=1)return false;
    tick+=250;
    return poll()&&a.revision==2&&a.sampledMs==tick;
}

bool lateFlash(){
    Device d;
    unsigned char pixels[80*45*4];
    std::memset(pixels,255,sizeof pixels);
    auto& flash=d.skyTextures.flashSlots[0];
    assert(!pollSkyFlash(&d,9,"A"));
    flash.selection=d.skyTextures.flashSelection;
    flash.fence=1;
    flash.mapped=pixels;
    std::fill_n(flash.projection,3,1.f);
    auto sample=[&](uint64_t frame){
        flash.submittedFrame=frame;
        flash.recordedCb=cb;
        submit(d,queue,VK_SUCCESS,true);
        d.complete=true;
        return bool(pollSkyFlash(&d,10,"A"));
    };
    assert(!sample(7)&&sample(9));
    if(sample(9)||sample(8))return false;
    d.complete=false;
    flash.submittedFrame=10;
    flash.recordedCb=cb;
    submit(d,queue,VK_SUCCESS,true);
    assert(!pollSkyFlash(&d,11,"B"));
    d.complete=true;
    return !pollSkyFlash(&d,12,"A")&&!flash.pending();
}

bool flashDirection(bool skip){
    Device d;
    auto& flash=d.skyTextures.flashSlots[0];
    unsigned char pixels[80*45*4];
    std::memset(pixels,0,sizeof pixels);
    pixels[4*(22*80+39)]=255;
    pixels[4*(22*80+40)]=255;
    assert(!pollSkyFlash(&d,10,"A"));
    flash.selection=d.skyTextures.flashSelection;
    flash.fence=1;
    flash.mapped=pixels;
    // At capture, the camera faced +X. It faces +Z when the GPU finishes.
    nlvk::FrameState state;
    state.inverseView[0]=state.inverseView[10]=0;
    state.inverseView[2]=-1;
    state.inverseView[8]=1;
    stamp(&flash,10,state);
    flash.recordedCb=cb;
    submit(d,queue,VK_SUCCESS,true);
    // World pass 11 has no camera. No flash poll was requested for it.
    d.complete=true;
    const auto sample=pollSkyFlash(&d,skip?12:11,"A");
    if(skip)return !sample;
    return sample&&sample->position[0]==1.f&&sample->position[1]==0.f&&sample->position[2]==0.f;
}

bool worldEmitters(){
    using namespace NorthlightParticleLights;
    Device d;
    auto& source=d.skyTextures.flashSlots[2];
    unsigned char pixels[ScreenSamples::Width*ScreenSamples::Height*4]{};
    auto* p=pixels+4*(45*ScreenSamples::Width+80);
    p[0]=255;p[1]=100;p[3]=64;
    p[4]=127;p[7]=30; // Weaker sample in the same tile.
    pixels[0]=pixels[3]=255; // Saturated depth must not create another source.
    assert(!pollParticleLights(&d,10,"A").count);
    source.selection=d.skyTextures.flashSelection;
    source.fence=1;
    source.mapped=pixels;
    nlvk::FrameState state;
    state.inverseView[0]=state.inverseView[10]=0;
    state.inverseView[2]=-1;
    state.inverseView[8]=1;
    state.inverseView[12]=70;
    stamp(&source,10,state);
    source.recordedCb=cb;
    submit(d,queue,VK_SUCCESS,true);
    assert(!pollParticleLights(&d,11,"A").count&&source.pending());
    d.complete=true;
    assert(!pollSkyFlash(&d,11,"A")&&source.pending());
    const auto result=pollParticleLights(&d,11,"A");
    if(result.count!=1||source.pending()||pollParticleLights(&d,11,"A").count)return false;
    const auto& s=result.samples[0];
    const float z=64*MaxDistance/255.f;
    if(std::fabs(s.position[0]-70-z)>1e-4f||std::fabs(s.position[1]+z/90)>1e-4f||
       std::fabs(s.position[2]+z/160)>1e-4f||s.rgb[0]!=1.f||s.rgb[1]!=100/255.f)return false;
    stamp(&source,11,state);
    source.recordedCb=cb;
    submit(d,queue,VK_SUCCESS,true);
    d.complete=true;
    return !pollParticleLights(&d,12,"B").count&&!source.pending();
}

int main(){
    assert(worldEmitters());
    bool marker=markerFailure(),expired=angularAge(1500,0),fresh=angularAge(1499,0);
    bool cycle=angularAge(10,1),strength=angularAge(10,2),flash=lateFlash();
    assert(angularAge(10,3)&&angularAge(10,4));
    resetAndDiscard();
    assert(teardown(false));
    bool drain=teardown(true),skip=flashDirection(true),direction=flashDirection(false);
    std::fprintf(stderr,"Sky markers=%d expired=%d source-age=%d disabled=%d strength=%d late-flash=%d teardown=%d skipped=%d direction=%d\n",
                 marker,expired,fresh,cycle,strength,flash,drain,skip,direction);
    const bool copy=angularSplit(During::Overwrite),race=angularSplit(During::Publish),black=angularSplit(During::Black);
    const bool aba=angularSplit(During::MapCycle),late=angularSplit(During::Expire),peer=angularSplit(During::OtherDevice);
    std::fprintf(stderr,"Angular unlocked-copy=%d newer=%d empty=%d map-cycle=%d expired=%d devices=%d\n",
                 copy,race,black,aba,late,peer);
    const bool allocation=angularAllocationRecovery();
    std::fprintf(stderr,"Angular allocation recovery=%d\n",allocation);
    return marker&&expired&&fresh&&cycle&&strength&&flash&&drain&&skip&&direction&&copy&&race&&black&&aba&&late&&peer&&allocation?0:1;
}
