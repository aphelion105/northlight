#include "performance_monitor.h"
#include "effect_cpu_costs.h"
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
    assert(at(costs,Family::Gi)==0);
    assert(costs.totalMs<=wall-19); // no family counts twice and the pause is left out
    double sum=0;
    for(double ms:costs.byFamilyMs)sum+=ms;
    assert(std::abs(sum-costs.totalMs)<1e-6);
    assert(takeCpuCosts(totals).totalMs==0);
}
int main(){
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
    for(double ms:costs.byFamilyMs)total+=ms;
    assert(total==costs.totalMs);
    Frame vk;
    assert(!vk.effectFamilyTiming&&!vk.effectsGpuPartial&&vk.effectsCpuMs<0&&vk.effectsGpuMs<0);
    vk.effectFamilyTiming=true;
    vk.effectsCpuMs=.75;
    vk.effectsGpuMs=costs.totalMs;
    vk.effectsGpuByFamilyMs=costs.byFamilyMs;
    vk.effectsGpuPartial=true;
    vk.effectsCpuByFamilyMs[unsigned(Family::Sky)]=.5;
    h.add(tick+=10,1000,true,vk);
    h.graph(t);
    assert(t.frame.effectFamilyTiming&&t.frame.effectsCpuMs==.75&&t.frame.effectsGpuMs==1.875);
    assert(t.frame.effectsGpuByFamilyMs==costs.byFamilyMs);
    assert(t.frame.effectsGpuPartial);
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
