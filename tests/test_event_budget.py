#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise D3D9 stream waits and Vulkan GPU sample coverage with deterministic inputs."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

renderer = fp.src('renderer.cpp').read_text()
methods = renderer[renderer.index('    void gpuBudgetFrame(){'):renderer.index('    void flushFrameIntervals(')]
submit = renderer[renderer.index('    enum class SceneBoundary'):renderer.index('    void waitPreviousFrameGpu()')]
layer = fp.src('effect_host.inl').read_text()
start = layer.index('    const float ms=float(t.pendingGpu.totalMs);')
layer_budget = layer[start:layer.index('    NorthlightPerformance::Frame sample;', start)]
harvest = layer[layer.index('bool hostHarvest('):layer.index('void hostStageWindowPresent(')]
recording = layer[layer.index('void hostBeginFrame('):layer.index('// Times work the host does not draw itself')]
timer = fp.src('vklayer_device_state.inl').read_text()
shadow_fields = timer[timer.index('    struct ShadowInterval {'):timer.index('    nlvk::WorldTimerPrefix prefix;')]
source = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "effect_gpu_costs.h"
#include "gpu_budget.h"
#include "gpu_stage_window.h"
#include "gpu_timer_slots.h"
#include "stream_stats.h"
namespace nlvk {using Family=NorthlightPerformance::Family;}
namespace NorthlightPerformance {
struct Monitor {bool active()const{return false;}};
Monitor store(){return {};}
}
namespace NorthlightRenderThreadProbe {bool profiling(){return false;}}
template<class... T>void logf(const char*,T...){}
namespace layer {
// Run the present-time budget and publication code without a device or query pool.
struct Timer {
    NorthlightGpuBudget::Controller budget;
    NorthlightPerformance::EffectGpuCosts pendingGpu,lastGpu;
    struct Passes {void clear(){} void add(nlvk::Family,const char*,double,double){}} pendingPasses,lastPasses;
    unsigned lastGpuTick=0,budgetChanges=0,budgetSamples=0,budgetPresents=0;
    double budgetMsSum=0;
};
std::atomic<unsigned> gpuBudgetLevel{0},gpuBudgetLastTick{0};
std::atomic<float> gpuBudgetLastMs{-1.f};
unsigned GetTickCount64(){return 1;}
void present(Timer& t,double elapsed,bool partial,unsigned budgetMs=4){
    constexpr float dt=1.f/60;
    constexpr bool profile=true,diagnostics=false;
    t.pendingGpu.add(NorthlightPerformance::Family::Fog,elapsed);
    t.pendingGpu.partial|=partial;
''' + layer_budget + r'''
}
void checkCoverage(){
    Timer t;
    t.budget.level=1;
    // 2.5 seconds at 1 ms with a missing 4 ms stage must not earn recovery.
    for(unsigned i=0;i<150;++i)present(t,1,true);
    assert(t.budget.level==1&&!t.budget.primed&&gpuBudgetLevel==1);
    assert(t.budgetSamples==0&&t.budgetMsSum==0);
    assert(t.lastGpu.partial&&t.lastGpu.totalMs==1&&gpuBudgetLastMs<0);
    for(unsigned i=0;i<60;++i)present(t,1,false);
    const auto held=t.budget;
    for(unsigned i=0;i<150;++i)present(t,5,true);
    assert(t.budget.level==1&&t.budget.under==held.under&&t.budget.smoothed==held.smoothed);
    assert(t.lastGpu.partial&&t.lastGpu.totalMs==5&&gpuBudgetLastMs<0);
    for(unsigned i=0;i<90;++i)present(t,1,false);
    assert(t.budget.level==0&&t.budgetSamples==150&&t.budgetMsSum==150);
    assert(!t.lastGpu.partial&&gpuBudgetLastMs==1);
    // A busy query ring can lose every timestamp. Do not count the previous
    // complete sum again as if it represented this interval.
    present(t,-1,true);
    assert(gpuBudgetLastMs<0&&t.budgetSamples==150);
    present(t,0,false);
    assert(gpuBudgetLastMs==0&&t.budgetSamples==151);
    Timer heavy;
    heavy.budget.level=1;
    for(unsigned i=0;i<36;++i)present(heavy,5,false);
    assert(heavy.budget.level==2&&heavy.budgetSamples==36);
    present(heavy,1,true,0);
    assert(heavy.budget.level==0&&!heavy.budget.primed);
}
// Exercise the real slot acquisition, recording and delayed harvest paths.
using VkCommandBuffer=unsigned;
using VkQueryPool=unsigned;
using VkResult=int;
enum {VK_NULL_HANDLE=0,VK_SUCCESS=0,VK_EVENT_RESET,VK_EVENT_SET,VK_NOT_READY,
      VK_STRUCTURE_TYPE_EVENT_CREATE_INFO,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
      VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
      VK_QUERY_RESULT_64_BIT=16,VK_QUERY_RESULT_WITH_AVAILABILITY_BIT=32};
struct VkEventCreateInfo {int type;};
struct HostTimer:Timer {
    static constexpr unsigned Slots=3,Stages=2;
    unsigned slot=0,pool=1,used[Slots]{},owner[Slots]{},reset[Slots]{},frames=0;
    bool open=false,overflow[Slots]{};
''' + shadow_fields + r'''
    nlvk::WorldTimerPrefix prefix;
    nlvk::GpuStageWindow stageWindow;
    nlvk::GpuStageWindow::Tag tags[Slots]{};
    nlvk::Family families[Slots][Stages]{};
    const char* names[Slots][Stages]{};
    uint64_t mask=~0ull;
    double msPerTick=1;
    struct Total {const char* name;double ms;unsigned n;};
    std::vector<Total> totals;
};
enum class Fault {None,Create,Reset,Busy,Owner};
struct Device {
    struct {HostTimer timer;} host;
    unsigned handle=1;
    Fault fault=Fault::None;
    int GetEventStatus(unsigned,unsigned){return fault==Fault::Busy?VK_EVENT_RESET:VK_EVENT_SET;}
    int CreateEvent(unsigned,const VkEventCreateInfo*,void*,unsigned* out){*out=7;return fault==Fault::Create?-1:VK_SUCCESS;}
    int ResetEvent(unsigned,unsigned){return fault==Fault::Reset?-1:VK_SUCCESS;}
    void CmdResetQueryPool(unsigned,unsigned,unsigned,unsigned){}
    void CmdSetEvent(unsigned,unsigned,unsigned){}
    void CmdWriteTimestamp(unsigned,unsigned,unsigned,unsigned){}
    int GetQueryPoolResults(unsigned,unsigned,unsigned,unsigned,size_t,unsigned long long*,size_t,unsigned){
        assert(false && "This fixture has no statistics pool");return VK_NOT_READY;
    }
    int GetQueryPoolResults(unsigned,unsigned,unsigned,unsigned count,size_t,uint64_t (*q)[2],size_t,unsigned){
        for(unsigned i=0;i<count;++i){q[i][0]=i;q[i][1]=1;}
        return VK_SUCCESS;
    }
};
unsigned hostTimingPeriod(){return 3600;}
void hostLogTiming(Device*,const char*){}
''' + harvest + recording + r'''
bool checkLoss(Fault fault){
    Device d;
    auto& t=d.host.timer;t.budget.level=1;
    constexpr auto family=nlvk::Family::Fog;
    hostBeginFrame(&d,10);
    const auto first=t.slot;
    const int q=hostStageBegin(&d,10,"cheap",family);
    assert(q>=0);hostStageEnd(&d,10,q);
    if(fault==Fault::Owner){
        // A second recording takes the timer while the first still has work.
        hostBeginFrame(&d,20);
        assert(hostStageBegin(&d,10,"expensive",family)<0);
    }else{
        assert(hostHarvest(&d,first));
        if(fault!=Fault::Create){t.reset[2]=8;t.owner[2]=30;}
        d.fault=fault;
        hostBeginFrame(&d,20);
        assert(!t.open&&(fault!=Fault::Create||!t.reset[t.slot]));
    }
    // Missing a stage must invalidate even an otherwise plausible cheap sum.
    present(t,fault==Fault::Owner?1:-1,false);
    const bool held=t.lastGpu.partial&&t.lastGpu.totalMs==1&&!t.budget.primed&&!t.budgetSamples&&gpuBudgetLastMs<0;
    bool delayed=true;
    if(fault==Fault::Owner){
        assert(hostHarvest(&d,first));
        present(t,-1,false);
        delayed=t.lastGpu.partial&&t.lastGpu.totalMs==1&&!t.budgetSamples;
    }else{
        d.fault=Fault::None;
        hostBeginFrame(&d,20);
    }
    const int recovered=hostStageBegin(&d,20,"complete",family);
    assert(recovered>=0);hostStageEnd(&d,20,recovered);
    assert(hostHarvest(&d,t.slot));
    present(t,-1,false);
    const bool resumed=t.budgetSamples==1&&!t.lastGpu.partial&&gpuBudgetLastMs==1;
    std::printf("GPU timer fault=%d held=%d delayed=%d resumed=%d\n",int(fault),held,delayed,resumed);
    return held&&delayed&&resumed;
}
bool checkRecordings(){
    Device disabled;
    auto& t=disabled.host.timer;t.pool=0;
    hostBeginFrame(&disabled,10);
    assert(hostStageBegin(&disabled,10,"off",nlvk::Family::Fog)<0&&!t.pendingGpu.partial);
    bool passed=true;
    for(auto fault:{Fault::Create,Fault::Reset,Fault::Busy,Fault::Owner})passed&=checkLoss(fault);
    return passed;
}
}
struct World {
    unsigned gpu=4,cpu=3,gl=0,cl=0;
    unsigned gpuBudgetMs(){return gpu;}unsigned actorShadowCpuMs(){return cpu;}
    void setGpuBudgetLevel(unsigned v){gl=v;}void setCpuBudgetLevel(unsigned v){cl=v;}
    unsigned effectiveActorShadowRadius(){return NorthlightGpuBudget::actorShadowRadius(40,cl);}
};
struct Timer {unsigned polls=0;bool poll(double& ms){++polls;ms=10;return true;}};
struct Device {
    World settings,*world=&settings;Timer timer,*gpuTimer=&timer;
    NorthlightStream::Counters counters;const NorthlightStream::Counters* streamStats=&counters;
    NorthlightGpuBudget::WaitSignal gpuBound,replayWait;
    NorthlightGpuBudget::Controller gpuBudget,cpuBudget;
    bool enabled=true,limitGpuLatency=true,latencyFailed=false,boundKnown=false,gpuLimited=false,replayKnown=false,cpuLimited=false;
    unsigned clockReads=0,terrainSceneSubmits=0,earlySceneSubmits=0;
    bool overlapScene=false;
    unsigned overlapSubmits=0,overlapBusy=0,overlapErrors=0;
    struct {std::int64_t QuadPart=1000000;}cpuFrequency;
    std::int64_t tick=1,boundQpc=0,gpuBudgetQpc=0,cpuBudgetQpc=0,cpuEffectsQpc=0;
    std::uint64_t eventGpuWaitPrevNs=0,replayWaitPrevNs=0,replaySkipPrev=0,latencyWaits=0;
    double latencyLastMs=0,latencyWaitMs=0,gpuBudgetLastMs=0,cpuBudgetLastMs=0;
    std::int64_t qpcNow(){++clockReads;return tick;}bool sampled(){return false;}static bool diagnostics(){return false;}
''' + methods + r'''
    void frame(std::uint64_t gpu=0,std::uint64_t replay=0){
        NorthlightStream::own(counters.eventGpuWaitNs,gpu);
        NorthlightStream::own(counters.eventReplayWaitNs,replay);
        tick+=16667;cpuEffectsQpc=10000;gpuBudgetFrame();cpuBudgetFrame();
    }
    void run(std::uint64_t gpu,std::uint64_t replay){frame();for(unsigned i=0;i<240;++i)frame(gpu,replay);}
};
struct Submission : Device {
    enum { S_OK=0,S_FALSE=1,D3DISSUE_END=1,D3DGETDATA_FLUSH=2 };
    static bool SUCCEEDED(int value){return value>=0;}
    struct Query {
        int ready=0,result=0,probes=0,issues=0,flushes=0;
        int GetData(void*,unsigned,unsigned flags){
            if(!flags){++probes;return ready;}
            assert(flags==D3DGETDATA_FLUSH&&issues==flushes+1);++flushes;return 1;
        }
        int Issue(unsigned flags){assert(flags==D3DISSUE_END);++issues;return result;}
    } query,*latencyQuery=&query,scene,*sceneEvent=&scene;
    bool scenePending=false,sceneFailed=false;
    struct {bool active=false;} hdr;
    bool latencyPending=true,earlySceneSubmit=false,nativeLightingSubmit=true;
    unsigned frame=7,terrainSubmitFrame=0,frameStartDrawCalls=100,drawCalls=4196;
''' + submit + r'''
    void lighting(){submitSceneBeforeEffects(SceneBoundary::Lighting);}
};
int main(){
    layer::checkCoverage();
    if(!layer::checkRecordings())return 1;
    {Submission s;s.lighting();s.run(1000000,0);s.lighting();
        s.gpuBound.reset();s.run(0,1000000);s.lighting();s.run(1000000,1000000);
        s.nativeLightingSubmit=false;s.lighting();s.nativeLightingSubmit=true;
        s.hdr.active=true;s.lighting();s.hdr.active=false;
        --s.drawCalls;s.lighting();++s.drawCalls;s.submitSceneBeforeEffects();
        assert(!s.query.probes&&s.latencyPending);
        for(int status:{1,-1}){s.query.ready=status;s.lighting();assert(s.latencyPending&&!s.query.issues);}
        s.query.ready=0;s.lighting();s.lighting();
        assert(!s.latencyPending&&s.query.probes==3&&s.query.issues==1&&s.query.flushes==1&&s.earlySceneSubmits==1);}
    {Submission s;s.run(1000000,1000000);s.query.result=-1;s.lighting();
        assert(s.query.issues==1&&!s.query.flushes&&!s.earlySceneSubmits);}
    {Submission s;s.earlySceneSubmit=true;s.nativeLightingSubmit=false;
        s.submitSceneBeforeEffects(Submission::SceneBoundary::Terrain);s.submitSceneBeforeEffects();
        assert(s.query.flushes==1&&s.terrainSubmitFrame==s.frame&&s.terrainSceneSubmits==1&&!s.earlySceneSubmits);}
    {Submission s;s.overlapScene=true;s.query.ready=1;s.lighting();assert(!s.scene.issues);
        s.run(1000000,1000000);s.lighting();s.lighting();
        assert(s.scene.issues==1&&s.latencyPending&&!s.query.issues&&!s.overlapErrors);}
    {Submission s;s.earlySceneSubmit=true;s.query.ready=1;
        s.submitSceneBeforeEffects();assert(!s.scene.issues&&s.latencyPending);
        s.overlapScene=true;s.submitSceneBeforeEffects(Submission::SceneBoundary::Terrain);
        assert(!s.scene.issues);s.submitSceneBeforeEffects();s.submitSceneBeforeEffects();
        assert(s.scene.issues==1&&s.scene.flushes==1&&s.overlapSubmits==1&&!s.query.issues&&s.latencyPending);
        ++s.frame;s.scene.ready=1;s.submitSceneBeforeEffects();
        assert(s.overlapBusy==1&&s.scene.flushes==1&&s.latencyPending);
        ++s.frame;s.scene.ready=0;s.submitSceneBeforeEffects();
        assert(s.scene.flushes==2&&s.scene.probes==2&&s.latencyPending);
        ++s.frame;s.query.ready=-1;s.submitSceneBeforeEffects();assert(s.scene.flushes==2&&s.latencyPending);
        ++s.frame;s.scene.result=-1;s.query.ready=1;s.submitSceneBeforeEffects();s.submitSceneBeforeEffects();
        assert(s.sceneFailed&&s.overlapErrors==1&&s.scene.issues==3&&s.scene.flushes==2&&s.latencyPending);
        ++s.frame;s.query.ready=0;s.submitSceneBeforeEffects();
        assert(s.query.flushes==1&&!s.latencyPending&&s.earlySceneSubmits==1);}
    {Device d;d.enabled=false;d.run(1000000,1000000);assert(!d.timer.polls&&!d.clockReads&&!d.settings.gl&&!d.settings.cl);
        d.enabled=true;d.run(1000000,0);assert(d.timer.polls&&d.clockReads&&d.settings.gl==3);}
    {Device d;d.run(1000000,0);assert(d.gpuBound.bound()&&d.settings.gl==3&&!d.settings.cl);
        for(unsigned i=0;i<800;++i)d.frame();assert(!d.settings.gl&&!d.settings.cl);}
    {Device d;d.run(0,1000000);assert(!d.gpuBound.bound()&&d.replayWait.bound()&&!d.settings.gl&&d.settings.cl==3);}
    {Device d;d.run(1000000,1000000);assert(d.settings.gl==3&&!d.settings.cl);}
    {Device d;d.run(0,0);assert(!d.settings.gl&&!d.settings.cl);}
    {Device d;d.latencyLastMs=1;d.run(0,0);assert(d.settings.gl==3&&!d.settings.cl);}
    {Device d;d.limitGpuLatency=false;d.run(0,1000000);assert(!d.boundKnown&&d.settings.gl==3&&d.settings.cl==3);}
    {Device d;d.settings.gpu=d.settings.cpu=0;d.run(1000000,1000000);assert(!d.settings.gl&&!d.settings.cl);}
    {Device d;d.frame(1000000000,1000000000);assert(d.gpuBound.smoothed==0&&d.replayWait.smoothed==0);
        d.frame();assert(d.gpuBound.smoothed==0&&d.replayWait.smoothed==0);
        d.frame(1000000,1000000);assert(d.gpuBound.smoothed>0&&d.replayWait.smoothed>0);
        d.counters.eventGpuWaitNs.store(0);d.counters.eventReplayWaitNs.store(0);d.frame();
        assert(d.gpuBound.smoothed<.5f&&d.replayWait.smoothed<.5f);
        d.boundQpc=0;d.gpuBound.reset();d.replayWait.reset();d.frame(1000000000,1000000000);
        assert(d.gpuBound.smoothed==0&&d.replayWait.smoothed==0);}
    {Device d;d.frame();NorthlightStream::own(d.counters.skippedFrames);d.frame();assert(d.replayWait.smoothed>0);}
    {Device d;d.frame();NorthlightStream::own(d.counters.presentNs,1000000);d.frame();assert(d.replayWait.smoothed>0);}
    std::puts("EVENT_BUDGET_PASS GPU/replay/mixed/game/legacy/off/reset/zero-transition/recovery; diagnostics disabled");
}
'''
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
cpp = out / 'event_budget.cpp'
cpp.write_text(source)
for optimization in ['-O2', '-O0']:
    exe = out / ('event_budget' + optimization + '.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', optimization,
                    '-UNDEBUG', *fp.test_include_flags(), str(cpp), '-o', str(exe)], env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True)
