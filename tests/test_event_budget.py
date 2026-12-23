#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Execute the renderer's actual budget methods with deterministic stream waits."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

renderer = fp.src('renderer.cpp').read_text()
methods = renderer[renderer.index('    void gpuBudgetFrame(){'):renderer.index('    void flushFrameIntervals(')]
submit = renderer[renderer.index('    enum class SceneBoundary'):renderer.index('    void waitPreviousFrameGpu()')]
source = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "gpu_budget.h"
#include "stream_stats.h"
namespace NorthlightRenderThreadProbe {bool profiling(){return false;}}
template<class... T>void logf(const char*,T...){}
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
