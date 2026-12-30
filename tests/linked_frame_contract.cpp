// The linked client collects old GPU slots after settings can already have changed.
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include "quality_settings.h"

#define WOWDECOMP_NORTHLIGHT
using VkResult=int;
constexpr VkResult VK_SUCCESS=0;
constexpr unsigned VK_QUERY_RESULT_64_BIT=1,VK_TRUE=1,kEffectsQueriesPerSlot=2;
struct Driver {
    unsigned waits=0,fence=0,reads=0;
    VkResult WaitForFences(int,int,const unsigned* selected,unsigned,uint64_t){
        ++waits;fence=*selected;return VK_SUCCESS;
    }
    VkResult GetQueryPoolResults(int,int,unsigned base,unsigned count,size_t size,uint64_t* values,size_t stride,unsigned){
        assert(count==2&&size==16&&stride==8&&base%2==0);
        ++reads;values[0]=1;values[1]=19;
        return VK_SUCCESS;
    }
} driver;
struct FrameSlot {
    bool effectsTimingValid=false,effectsGpuTiming=true;
    unsigned effectsQueries=2;
    uint64_t serial=0;
    struct Interval {unsigned stage=0;double cpuMs=1;} effectsIntervals[1];
    bool presented=false,queuePending=false;
    unsigned fence=0;
};
namespace submission {
struct Result {bool success=false;};
enum class State {Ready,Stalled,Failed};
State status[3];
unsigned blocking=0;
bool Take(unsigned index,bool wait,Result& result){
    if(wait)++blocking;
    if(status[index]==State::Stalled){assert(!wait);return false;}
    result.success=status[index]==State::Ready;
    return true;
}
}
namespace gxvk::vk::frame {
struct EffectsTimingSample {
    uint64_t serial=0;
    double cpuMs=-1,gpuMs=-1;
    struct Stage {double cpuMs=0,gpuMs=0;unsigned intervals=0;} stages[1];
};
struct State {
    Driver* dapi=&driver;
    int device=1,effectsTimingPool=1;
    FrameSlot slots[3];
    uint64_t serial=20,completed=0,submitted=0;
    unsigned fi=0,queueHead=0,queued=0,queuedPresents=0,slotCount=3;
    EffectsTimingSample effectsTimingSample;
    bool effectsTimingActive=false,failed=false;
    uint64_t effectsTimestampMask=UINT64_MAX;
    double effectsTimestampMs=.5;
    struct {unsigned serialWaits=0;} stats;
} s;
uint64_t Serial(){return s.serial;}
void Fail(const char*,VkResult){s.failed=true;}
void RecordSubmission(const submission::Result& result,FrameSlot&,bool){s.failed|=!result.success;}
void Poll(){}
#include "linked_frame_contract.inc"
}
namespace GxEffects=gxvk::vk::frame;
namespace NorthlightNativeClient {
bool monitoring=false;
bool vulkanWantsEffectsTiming(){return monitoring;}
}
NorthlightQuality::Settings quality;
struct {void shutdown(){}} effectPrepJobs;
struct {
    unsigned steps=0;
    void reset(){steps=0;}
    void update(float budget,float gpu,float dt){assert(budget>0&&gpu==9&&dt>=0);++steps;}
} effectsGpuBudget;
uint64_t effectsGpuSampleSerial=0;
std::chrono::steady_clock::time_point effectsGpuSampleAt;
#include "linked_budget_contract.inc"

void waitCases(){
    using namespace GxEffects;
    for(unsigned head=0;head<3;++head){
        s={};driver={};
        s.queueHead=head;s.queued=s.queuedPresents=3;s.submitted=12;
        submission::blocking=0;
        for(unsigned i=0;i<3;++i){
            const auto idx=(head+i)%3;
            auto& slot=s.slots[idx];
            slot.serial=10+i;slot.fence=100+i;slot.queuePending=slot.presented=true;
            submission::status[idx]=i==1?submission::State::Stalled:i?submission::State::Failed:submission::State::Ready;
        }
        assert(!WaitSerial(13)&&!driver.waits);
        assert(WaitSerial(10)&&s.completed==10&&driver.fence==100&&driver.waits==1&&s.queued==2);
        assert(!s.failed&&s.queuedPresents==2&&submission::blocking==1);
        assert(WaitSerial(10)&&driver.waits==1);
        submission::status[(head+1)%3]=submission::State::Ready;
        assert(!WaitSerial(12)&&s.failed&&driver.waits==1&&s.completed==10&&!s.queued);
    }
    s={};driver={};
    s.slots[2].serial=s.submitted=22;s.slots[2].fence=501;
    assert(WaitSerial(21)&&s.completed==22&&driver.fence==501&&driver.waits==1);
}

void delayed(uint64_t serial){
    auto& slot=GxEffects::s.slots[0];
    slot.serial=serial;slot.effectsTimingValid=true;
}
void collect(){
    GxEffects::CollectEffectsTiming(GxEffects::s.slots[0]);
    update(true);update(true);
}
bool changed(unsigned mode){
    using namespace GxEffects;
    s={};driver={};quality={};effectsGpuBudget.reset();effectsGpuSampleSerial=0;effectsGpuSampleAt={};
    quality.diagnostics=1;
    NorthlightNativeClient::monitoring=true;
    update(true);
    delayed(17);collect();
    assert(effectsGpuBudget.steps==1&&driver.reads==1);
    delayed(18);
    auto next=quality;
    switch(mode){
        case 0: ++next.gpuBudgetMs;break;
        case 1: next.preset=NorthlightQuality::Preset::Balanced;break;
        case 2: next.renderProfile=1;break;
        case 3: update(false);break;
        case 4: next.gpuBudgetMs=0;apply(next);update(true);next.gpuBudgetMs=4;break;
    }
    apply(next);
    update(true);
    collect();
    const bool clear=!effectsGpuBudget.steps&&driver.reads==1;
    delayed(19);collect();
    const bool fresh=effectsGpuBudget.steps==1;
    s.serial=24;
    assert(!LatestEffectsTiming().serial);
    std::printf("Linked timing transition=%u stale rejected=%d fresh=%d\n",mode,clear,fresh);
    return clear&&fresh;
}
bool linkedProbeCases();
#include "linked_shore_cases.inl"
int main(){
    waitCases();
    linkedShore::test();
    bool passed=linkedProbeCases();
    for(unsigned i=0;i<5;++i)passed&=changed(i);
    return passed?0:1;
}
