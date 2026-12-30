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
for consumer in ('lastWaterGap=sample.largestFree', 'world->coldLargestFree=sample.largestFree', 'nativeViewMemory.update('):
    assert fresh and consumer in fresh.group(2) and sampling.count(consumer) == 1, f'Stale sample reaches {consumer}'
allowed = ['!(' + p + ')' for p in predicates]
harness = r'''
#include "memory_guard.h"
#include <cassert>
#include <iostream>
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
        if(done!=1020u)memoryGuard.trimDeferred();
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
    std::cout<<"Precipitation admission: production gate; sustained geometry demand, actual low memory and recovery passed\n";
}
'''.replace('__PREDICATES__', ','.join(allowed))
with tempfile.TemporaryDirectory(prefix='northlight-surface-admission-') as tmp:
    cpp = Path(tmp) / 'admission.cpp'
    exe = Path(tmp) / 'admission.exe'
    cpp.write_text(harness, encoding='utf-8')
    compiler=[str(fp.zig()),'c++','-target','x86_64-windows-gnu'] if os.name=='nt' else ['clang++']
    subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', *fp.test_include_flags(), str(cpp), '-o', str(exe)], env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], env=fp.zig_env(), check=True)
