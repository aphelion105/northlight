# northlight-test: requires=cxx
"""Run every surface admission predicate against the production memory guard."""

from source_units import source_text
from pathlib import Path
import re
import os
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

source = source_text(fp.src('renderer.cpp'), encoding='utf-8')
weather = source[source.index('    void surfaceWeather()'):source.index('    void renderEffects()')]
predicates = re.findall(r'!?memoryGuard\.(?:pressure|capsHalved|surfacesSuspended)\(\)', weather)
assert predicates == ['memoryGuard.surfacesSuspended()'], 'Review the supplemental weather memory gate'
assert 'debugMode||worldDebug||waterSurfacePaused()' in fp.src('device_tideglass.inl').read_text()
assert 'if(coordinatedWater&&cooperativeWater.RegionBudgetReady())' in source
assert 'reflectionPressure.update(available,lastWaterGap,memoryGuard.surfacesSuspended())' in source
assert 'if((native&&presentation.stream)||dxvkX86)' in source and 'modelNormals->keepLiveTargetOnTrim(!useWineVirtualMemoryBias())' in source
assert 'trimSuspendedWater=cooperativeWaterEnabled&&memoryGuard.surfacesSuspended()&&' in source
sampling = source[source.index('const auto decision=memoryGuard.update('):source.index('if(decision.afterTrim)')]
fresh = re.search(r'(?ms)^([ \t]*)if\(decision\.fresh\)\{\n(.*?)^\1\}', sampling)
for consumer in ('lastWaterGap=sample.largestFree', 'world->coldLargestFree=sample.largestFree'):
    assert fresh and consumer in fresh.group(2) and sampling.count(consumer) == 1, f'Stale sample reaches {consumer}'
# Exercise the renderer's actual native x86 admission block on both host widths.
view = fp.src('native_view_distance.h').read_text(encoding='utf-8')
limit = view[view.index('namespace NorthlightNativeViewDistance {'):view.index('inline float effectiveDistance(')] + '}'
admission = sampling[sampling.index('if(decision.fresh){'):sampling.index('memoryTrim=decision.trim;')]
assert admission.count('nativeViewMemory.update(') == admission.count('sizeof(void*)==4') == 1
admission = admission.replace('sizeof(void*)==4', 'true')
allowed = ['!(' + p + ')' for p in predicates]
harness = r'''
#include "memory_guard.h"
#include <atomic>
#include <cassert>
#include <iostream>
__ADDRESS_LIMIT__
namespace NorthlightBackend { enum class Kind {Native}; }
using DWORD=uint32_t;
static void logf(const char*,...){}
static bool useWineVirtualMemoryBias(){return false;}
using namespace NorthlightMemoryGuard;
int main(){
    Guard memoryGuard;
    auto check=[&](bool expected){const bool allowed[]={__PREDICATES__};for(bool value:allowed)assert(value==expected);};
    check(true);
    // Actual player log: healthy address space, geometry waits for its larger floor.
    auto entry=memoryGuard.update(751*MiB,557*MiB,1000,768*MiB);
    assert(entry.entered&&entry.demand&&entry.trim&&memoryGuard.pressure()&&!memoryGuard.capsHalved());check(true);
    for(unsigned tick=2000;tick<120000;tick+=1000){memoryGuard.update(734*MiB,557*MiB,tick,768*MiB);check(true);}
    // Cache pressure can span multiple maps. Keep the passes on until the
    // process approaches its reserve, then resume before full cache growth.
    memoryGuard.update(300*MiB,100*MiB,120000,768*MiB);assert(memoryGuard.capsHalved());check(true);
    memoryGuard.update(191*MiB,200*MiB,120100,0);check(false);
    memoryGuard.update(255*MiB,200*MiB,120200,0);check(false);
    memoryGuard.update(256*MiB,40*MiB,120300,0);check(true);
    memoryGuard.update(500*MiB,29*MiB,120400,0);check(false);
    memoryGuard.update(500*MiB,39*MiB,120500,0);check(false);
    memoryGuard.update(500*MiB,200*MiB,121000,0);assert(memoryGuard.capsHalved());check(true);
    memoryGuard.update(900*MiB,557*MiB,122000,0);check(true);
    memoryGuard.update(900*MiB,557*MiB,132000,0);assert(!memoryGuard.pressure());check(true);
    // A sampler walk can straddle physical retirement, including tick wrap.
    // It must not reopen weather or start the full-cap recovery hold.
    for(std::uint32_t done:{1020u,0xfffffff0u,4u}){
        memoryGuard=Guard{};
        assert(memoryGuard.update(180*MiB,20*MiB,done-20).trim);check(false);
        if(done!=1020u){
            memoryGuard.trimDeferred();
            // The reaper has freed some owners, but the batch is still in flight.
            const auto partial=memoryGuard.update(900*MiB,300*MiB,done-2,0,done-10);
            assert(memoryGuard.retiring()&&!partial.fresh&&!partial.afterTrim&&!partial.recovered);
            assert(memoryGuard.canDeferInputs());check(false);
        }
        memoryGuard.trimCompleted(done);
        for(auto start:{done-10,done}){
            const auto stale=memoryGuard.update(900*MiB,300*MiB,done+20,0,start);
            assert(!stale.fresh&&!stale.afterTrim&&!stale.recovered&&memoryGuard.canDeferInputs());
            check(false);
        }
        const auto firstFresh=memoryGuard.update(900*MiB,300*MiB,done+10020,0,done+10010);
        assert(firstFresh.fresh&&firstFresh.afterTrim&&!firstFresh.recovered&&memoryGuard.capsHalved()&&!memoryGuard.canDeferInputs());
        check(true);
        assert(!memoryGuard.update(900*MiB,300*MiB,done+20019).recovered);
        assert(memoryGuard.update(900*MiB,300*MiB,done+20020).recovered);
    }
    // A fresh critical sample must still suspend surfaces after a demand-only trim.
    memoryGuard=Guard{};
    assert(memoryGuard.update(720*MiB,300*MiB,1000,768*MiB).trim);check(true);
    memoryGuard.trimCompleted(1010);
    const auto low=memoryGuard.update(180*MiB,20*MiB,1030,0,1011);
    assert(low.fresh&&low.afterTrim&&low.capsChanged&&low.halfCaps);check(false);
    // Deterioration during a demand-only retirement still needs immediate protection.
    memoryGuard=Guard{};
    assert(memoryGuard.update(720*MiB,300*MiB,1000,768*MiB).trim);check(true);
    memoryGuard.trimDeferred();
    const auto worse=memoryGuard.update(180*MiB,20*MiB,1010,0,1005);
    assert(worse.fresh&&worse.capsChanged&&worse.halfCaps&&!worse.trim&&memoryGuard.retiring());check(false);
    const auto transient=memoryGuard.update(256*MiB,40*MiB,1020);
    assert(!transient.fresh&&!transient.trim);check(false);
    memoryGuard.trimCompleted(1030);
    assert(memoryGuard.update(256*MiB,40*MiB,1040).afterTrim);check(true);
    // A region can shrink below the view cap before a deferred batch drains.
    // Enforce the cap now. No part of the 12 s recovery hold may precede the drain.
    memoryGuard=Guard{};
    NorthlightNativeViewDistance::AddressSpaceLimit nativeViewMemory;
    const auto selectedBackend=NorthlightBackend::Kind::Native;
    struct World { uint64_t coldLargestFree=0; } state,*world=&state;
    const auto observe=[&](uint64_t largest,DWORD tick,DWORD start){
        struct {uint64_t availableVirtual,largestFree;DWORD tick;} sample{1600*MiB,largest,tick};
        const auto decision=memoryGuard.update(sample.availableVirtual,largest,tick,0,start);
        __ADMISSION__
        return decision;
    };
    assert(observe(120*MiB,1000,990).trim&&!nativeViewMemory.limited());
    memoryGuard.trimDeferred();
    observe(95*MiB,1100,1090);
    assert(nativeViewMemory.limited()&&NorthlightNativeViewDistance::pressureLimit.load());
    observe(300*MiB,1200,1190);
    observe(300*MiB,13200,13190);
    assert(nativeViewMemory.limited()&&world->coldLargestFree==120*MiB);
    memoryGuard.trimCompleted(13300);
    observe(300*MiB,13400,13300);
    assert(nativeViewMemory.limited()&&world->coldLargestFree==120*MiB);
    assert(observe(300*MiB,14000,13990).afterTrim);
    observe(300*MiB,25999,25990);
    assert(nativeViewMemory.limited());
    observe(300*MiB,26000,25999);
    assert(!nativeViewMemory.limited()&&!NorthlightNativeViewDistance::pressureLimit.load());
    std::cout<<"Precipitation admission: production gate; sustained geometry demand, actual low memory and recovery passed\n";
}
'''.replace('__PREDICATES__', ','.join(allowed)).replace('__ADDRESS_LIMIT__', limit).replace('__ADMISSION__', admission)
with tempfile.TemporaryDirectory(prefix='northlight-surface-admission-') as tmp:
    cpp = Path(tmp) / 'admission.cpp'
    exe = Path(tmp) / 'admission.exe'
    cpp.write_text(harness, encoding='utf-8')
    compiler=[str(fp.zig()),'c++','-target','x86_64-windows-gnu'] if os.name=='nt' else ['clang++']
    subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', *fp.test_include_flags(), str(cpp), '-o', str(exe)], env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], env=fp.zig_env(), check=True)
