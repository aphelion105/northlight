#include "performance_monitor.h"
#include "effect_cpu_costs.h"
#include "native_vulkan_timing.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <thread>
static void familyCpuTimes(){
    using namespace NorthlightPerformance;
    const auto work=[]{std::this_thread::sleep_for(std::chrono::milliseconds(20));};
    const auto at=[](const EffectCpuCosts& c,Family f){return c.byFamilyMs[unsigned(f)];};
    FamilyCpuTotals totals{};
    {const CpuFamilyScope unmeasured(Family::Fog);work();}
    {FamilyCpuClock off(totals,false);const CpuFamilyScope fog(Family::Fog);work();}
    assert(takeCpuCosts(totals).totalMs==0);

    const auto start=std::chrono::steady_clock::now();
    {
        FamilyCpuClock clock(totals,true);
        work();
        {
            const CpuFamilyScope fog(Family::Fog);
            work();
            {const CpuFamilyScope sky(Family::Sky);work();}
            {FamilyCpuClock nested(totals,true);work();}
            clock.pause();work();clock.resume();
        }
        std::thread([&]{const CpuFamilyScope other(Family::Gi);work();}).join();
    }
    const double wall=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    const auto costs=takeCpuCosts(totals);
    assert(at(costs,Family::Sky)>=19&&at(costs,Family::Fog)>=38&&at(costs,Family::Other)>=38);
    assert(at(costs,Family::Gi)<0);
    assert(costs.totalMs<=wall-19); // no family counts twice and the pause is left out
    double sum=0;
    for(double ms:costs.byFamilyMs)if(ms>=0)sum+=ms;
    assert(std::abs(sum-costs.totalMs)<1e-6);
    assert(takeCpuCosts(totals).totalMs==0);
}
static void nativeVulkanTimes(){
    namespace N=NorthlightNativeClient;
    namespace P=NorthlightPerformance;
    using F=P::Family;
    using S=N::VulkanEffectStage;
    N::VulkanEffectsTiming measured;
    measured.serial=7;
    measured.cpuMs=10;measured.gpuMs=16;
    // Intervals are already summed by the native frame slot.
    measured.stages[unsigned(S::ContactAO)]={1,3,2};
    measured.stages[unsigned(S::HdrBloom)]={2,4,1};
    measured.stages[unsigned(S::ProbeGI)]={3,4,2};
    measured.stages[unsigned(S::OpaqueLighting)]={2,1,1};
    measured.stages[unsigned(S::HdrInterface)]={1,1,1};
    P::Frame sample;
    N::publishVulkanCosts(sample,measured);
    assert(sample.effectsCpuMs==10&&sample.effectsGpuMs==16);
    assert(sample.effectsCpuByFamilyMs[unsigned(F::AoBloom)]==1&&sample.effectsGpuByFamilyMs[unsigned(F::AoBloom)]==3);
    assert(sample.effectsCpuByFamilyMs[unsigned(F::Hdr)]==3&&sample.effectsGpuByFamilyMs[unsigned(F::Hdr)]==5);
    assert(sample.effectsCpuByFamilyMs[unsigned(F::Gi)]==3&&sample.effectsGpuByFamilyMs[unsigned(F::Gi)]==4);
    assert(sample.effectsCpuByFamilyMs[unsigned(F::Other)]==3&&sample.effectsGpuByFamilyMs[unsigned(F::Other)]==4);
    assert(sample.effectsCpuByFamilyMs[unsigned(F::Settings)]<0&&sample.effectsGpuByFamilyMs[unsigned(F::Settings)]<0);
    assert(sample.details.count==6);
    const auto* shared=sample.details.find(F::Other,"Shared frame work");
    assert(shared&&shared->cpuMs==1&&shared->gpuMs==3);
    const auto* bloom=sample.details.find(F::Hdr,"HDR bloom");
    assert(bloom&&bloom->cpuMs==2&&bloom->gpuMs==4);
    measured.gpuMs=-1;
    P::Frame cpuOnly;
    N::publishVulkanCosts(cpuOnly,measured);
    assert(cpuOnly.familyCpuAvailable&&!cpuOnly.familyGpuAvailable&&cpuOnly.effectsGpuMs<0);
    const auto* ui=cpuOnly.details.find(F::Hdr,"HDR interface and presentation");
    assert(ui&&ui->cpuMs==1&&ui->gpuMs<0);
    P::Frame empty;
    N::publishVulkanCosts(empty,{});
    assert(!empty.familyCpuAvailable&&!empty.familyGpuAvailable&&!empty.details.count);
}
int main(){
    nativeVulkanTimes();
    familyCpuTimes();
    using namespace NorthlightPerformance;History h;Frame f;f.at=1;f.streamed=true;
    h.add(0,1000,true,f);for(unsigned i=1;i<=1000;++i)h.add(i*10,1000,true,f);
    auto t=h.read();assert(t.samples==1000&&t.fps==100&&t.low1==100&&t.low01==100&&t.graphCount==240);
    f.eventWaitNs=141000000;f.queueIdleNs=9000000;h.add(10141,1000,true,f);t=h.read();assert(t.maxMs==141&&t.frame.eventWaitMs==141&&t.frame.queueIdleMs==9&&t.low01<20);
    const auto before=t.samples;h.add(20000,1000,false,f);h.add(25000,1000,true,f);assert(h.read().samples==before&&h.read().frame.eventWaitMs<0);
    h.add(25010,1000,true,f);assert(h.read().samples==before+1);h.add(30000,1000,true,f);assert(h.read().samples==before+1);
    h.reset();h.add(0,1000,true,f);for(unsigned i=1;i<99;++i)h.add(i*16,1000,true,f);assert(h.read().low1<0&&h.read().low01<0);
    h.add(99*16,1000,true,f);h.add(100*16,1000,true,f);assert(h.read().low1==62.5&&h.read().low01<0);
    for(unsigned i=101;i<6000;++i)h.add(i*16,1000,true,f);t=h.read();assert(t.samples==4096&&t.low01==62.5&&t.graph[239]==16);
    // A full history must not delay the current reading after a speed change.
    h.reset();int64_t tick=0;h.add(tick,1000,true,f);
    for(unsigned i=0;i<5000;++i)h.add(tick+=10,1000,true,f);
    for(unsigned i=0;i<5;++i)h.add(tick+=50,1000,true,f);
    t=h.read();assert(t.samples==4096&&t.fps==20&&1000/t.meanMs>99&&t.low1>60&&t.low01==20);
    for(unsigned i=0;i<25;++i)h.add(tick+=10,1000,true,f);
    t=h.read();assert(t.fps==100&&t.low01==20); // Lows keep the older slow frames.
    h.add(tick+=1000,1000,false,f);assert(h.read().fps<0);
    h.add(tick+=1000,1000,true,f);assert(h.read().fps<0);
    h.add(tick+=50,1000,true,f);assert(h.read().fps==20);
    EffectGpuCosts costs;
    assert(costs.totalMs<0);
    costs.add(Family::Fog,.5);
    costs.add(Family::Sky,.25);
    costs.add(Family::Fog,1.);
    costs.add(Family::Other,.125);
    assert(costs.totalMs==1.875);
    assert(costs.byFamilyMs[unsigned(Family::Fog)]==1.5);
    assert(costs.byFamilyMs[unsigned(Family::Other)]==.125);
    double total=0;
    assert(costs.byFamilyMs[unsigned(Family::Hdr)]<0);
    costs.add(Family::Hdr,0);
    costs.add(Family::Hdr,NAN);
    costs.add(Family::Hdr,-1);
    assert(costs.byFamilyMs[unsigned(Family::Hdr)]==0);
    for(double ms:costs.byFamilyMs)if(ms>=0)total+=ms;
    assert(total==costs.totalMs);
    EffectDetails detail,delayed;
    char name[]="Lamp fog";
    detail.add(Family::Fog,name,.125);name[0]='?';
    detail.add(Family::Fog,"Lamp fog",.25);
    detail.add(Family::Lights,"Lamp fog",0);
    delayed.add(Family::Fog,"Lamp fog",-1,.75);
    detail.merge(delayed);
    assert(detail.count==2&&!detail.partial);
    const auto* fog=detail.find(Family::Fog,"Lamp fog");
    assert(fog&&fog->cpuMs==.375&&fog->gpuMs==.75);
    assert(detail.find(Family::Lights,"Lamp fog")->gpuMs<0);
    for(unsigned i=0;i<EffectDetails::Capacity;++i){
        char label[32];std::snprintf(label,sizeof label,"stage %u",i);
        delayed.add(Family::Other,label,.01);
    }
    assert(delayed.count==EffectDetails::Capacity&&delayed.partial);
    delayed.clear();assert(!delayed.count&&!delayed.partial);
    FamilyCpuTotals totals{};CpuDetailCollector collector;
    {
        FamilyCpuClock clock(totals,true,&collector);
        CpuFamilyScope pass(Family::Fog,"Fog");
        {CpuFamilyScope shadow(Family::Shadows,"Shadow");}
    }
    collector.take(delayed);
    assert(delayed.find(Family::Fog,"Fog")&&delayed.find(Family::Shadows,"Shadow"));
    const auto cpu=takeCpuCosts(totals);
    double measured=0;
    for(unsigned i=0;i<delayed.count;++i)measured+=delayed.rows[i].cpuMs;
    assert(std::abs(cpu.totalMs-measured)<1e-6);
    collector.take(delayed);assert(!delayed.count);
    Frame vk;
    assert(!vk.effectFamilyTiming&&!vk.effectsGpuPartial&&vk.effectsCpuMs<0&&vk.effectsGpuMs<0);
    EffectCpuCosts host;host.totalMs=.75;host.byFamilyMs[unsigned(Family::Sky)]=.5;
    vk.details=detail;costs.partial=true;
    FamilyPanel panel;
    setFamilyCosts(vk,&host,nullptr);panel.observe(vk,true);
    assert(vk.familyCpuAvailable&&!vk.familyGpuAvailable&&panel.peaks.find(Family::Fog,"Lamp fog")->gpuMs<0);
    setFamilyCosts(vk,nullptr,&costs);panel.observe(vk,false);
    assert(panel.gpuMax[unsigned(Family::Fog)]<0);
    panel.observe(vk,true);
    assert(panel.peaks.find(Family::Fog,"Lamp fog")->gpuMs==.75);
    assert(panel.peaks.find(Family::Fog,"Lamp fog")->cpuMs==.375);
    Frame missing;setFamilyCosts(missing,nullptr,nullptr);panel.observe(missing,true);
    assert(panel.hasMax&&panel.gpuMax[unsigned(Family::Fog)]==1.5);
    panel.reset();assert(!panel.hasMax&&!panel.peaks.count&&panel.gpuMax[unsigned(Family::Fog)]<0);
    setFamilyCosts(vk,&host,&costs);
    h.add(tick+=10,1000,true,vk);
    h.graph(t);
    assert(t.frame.effectFamilyTiming&&t.frame.effectsCpuMs==.75&&t.frame.effectsGpuMs==1.875);
    assert(t.frame.effectsGpuByFamilyMs==costs.byFamilyMs);
    assert(t.frame.effectsGpuPartial);
    assert(t.frame.details.count==2&&t.frame.details.find(Family::Fog,"Lamp fog")->gpuMs==.75);
    assert(t.frame.effectsCpuByFamilyMs==vk.effectsCpuByFamilyMs);
    assert(t.frame.eventWaitMs<0&&t.frame.queueIdleMs<0);
    h.add(tick+=2001,1000,true,f);assert(h.read().fps<0);
    h.add(tick+=10,1000,true,f);assert(h.read().fps==100);
    h.add(tick,1000,true,f);assert(h.read().fps<0);
    h.add(tick+=50,1000,true,f);assert(h.read().fps==20);
    Store s;assert(!s.active());s.publish(1,1,1000,true,f);s.touch(1);assert(s.wanted(1)&&!s.wanted(2));s.publish(1,1000,1000,true,f);s.publish(1,1010,1000,true,f);assert(s.read(1,t)&&t.fps==100);
    for(unsigned i=1;i<=240;++i){s.publish(1,1010+i,1000,true,f);assert(s.graph(1,t)&&t.graph[t.graphCount-1]==1&&t.samples==i+1&&t.fps==100);}
    assert(s.read(1,t)&&t.fps>900);s.reset(1);assert(s.graph(1,t)&&!t.graphCount&&!t.samples);s.detach(1);assert(!s.wanted(1));
    std::puts("PERFORMANCE_MONITOR_PASS current-fps-250ms drop-recovery low-percent-means warmup=100/1000 diagnostic-focus-gap-breaks ring-wrap event-141ms counters owner-lease");
}
