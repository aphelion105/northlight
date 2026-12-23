#include "world_gi.h"
#include "address_space_snapshot.h"
#include "memory_switches.h"
#include "process_memory_windows.h"
#include "transient_storage.h"
#include <d3d9.h>
#include "dxvk_legacy_target.h"
#include <cassert>
#include <cstdio>
#include <thread>
using namespace NorthlightGI;
namespace {
bool sites=false,coverage=false,owner=false,client=false;
void sink(const char* line){
    if(std::strstr(line,"MEMMAP cpp-live ")){
        sites=true;
        assert(std::strstr(line,"droppedLarge=")&&std::strstr(line,"droppedSmall=")&&std::strstr(line,"clientSampleMiB="));
    }
    if(std::strstr(line,"MEMMAP segment-owner ")&&std::strstr(line,"owner=Wow.exe-CRT"))client=true;
    if(std::strstr(line,"MEMMAP segment-coverage "))coverage=true;
    if(std::strstr(line,"MEMMAP segment-owner ")&&std::strstr(line,"default=0"))owner=true;
}
void checkWindow(){
    TexelWindow::Writer writer;
    std::vector<uint8_t> source(1u<<20);
    std::vector<WorldMaterial> images(52);
    auto write=[&](unsigned i){
        std::fill(source.begin(),source.end(),uint8_t(i+1));
        auto& m=images[i];m.width=m.height=512;m.sharedTexelBytes=source.size();
        m.window=writer.put(source.data(),unsigned(source.size()));
    };
    for(unsigned i=0;i<36;i++)write(i);
    const auto held=images[0].texels();
    WorldMaterial alias;alias.shareTexelsFrom(images[2]);
    std::vector<std::thread> threads;
    for(unsigned n=0;n<8;n++)threads.emplace_back([&,n]{
        for(unsigned j=0;j<3200;j++){
            const auto i=(j*31+n*17)%36;
            TexelWindow::Pin pin;
            const auto& image=*images[i].window;
            const auto at=((j*7+n)%15+1)*TexelWindow::Page;
            auto* p=image.sample(at-4,pin);assert(p[0]==i+1&&p[3]==i+1);
            p=image.sample(at,pin);assert(p[0]==i+1&&p[3]==i+1);
        }
    });
    for(unsigned i=36;i<images.size();++i)write(i);
    for(auto& thread:threads)thread.join();
    assert(held[0]==1&&held[held.size()-1]==1);
    assert(alias.texelIdentity()==images[2].texelIdentity()&&alias.texels()==images[2].texels());
    const auto stats=TexelWindow::stats();
    assert(stats.peak<=TexelWindow::Limit&&stats.backing==52u<<20&&stats.evictions&&stats.failures==0);
    auto a=writer.put(source.data(),4096);source[0]=77;auto b=writer.put(source.data(),4096);
    assert(a->section==b->section);
    TexelWindow::Pin pin;assert(a->sample(0,pin)[0]==52&&b->sample(0,pin)[0]==77);
}
}
int main(){
    static_assert(sizeof(void*)==4);
    NorthlightMemorySwitches::configure(true);
    {
        using namespace NorthlightMemoryAdmission;
        const NorthlightGeometryMemory::Budget need{64u<<20,8u<<20,true};
        bool exact=true;NorthlightMemoryAdmission::Probe cold;
        assert(NorthlightGeometryMemory::admits(processSample(cold,need,&exact,1),need));
        assert(!exact&&cold.stats().reserveHits==1&&!cold.stats().fullScans);
        const auto address=locateFreeBlock(16u<<20);assert(address);
        publishHint(uintptr_t(address),uintptr_t(address+(16u<<20)-1));
        NorthlightMemoryAdmission::Probe hinted;assert(NorthlightGeometryMemory::admits(processSample(hinted,need,&exact,2),need));
        assert(!exact&&hinted.stats().hintHits==1&&!hinted.stats().reserveChecks&&!hinted.stats().fullScans);
        auto* occupied=VirtualAlloc(reinterpret_cast<void*>(uintptr_t(address)),16u<<20,MEM_RESERVE,PAGE_NOACCESS);
        assert(occupied);
        // VirtualQuery may have returned a much larger suffix on the first
        // read. Forget that still-free tail to isolate the stale sampler hint.
        hinted.invalidate();
        const auto next=processSample(hinted,need,&exact,3);
        assert(!exact&&NorthlightGeometryMemory::admits(next,need)&&hinted.stats().reserveHits==1&&!hinted.stats().fullScans);
        assert(VirtualFree(occupied,0,MEM_RELEASE));publishHint(0,0);
        std::puts("PASS x86 bounded admission with a real occupied hint, fresh fallback, zero full scans");
    }
    {
        NorthlightTransient::Vector<unsigned> a(40000,17),b;
        b.swap(a);assert(b[39999]==17&&NorthlightTransient::liveBlocks==1);
        assert(NorthlightTransient::liveBytes==b.capacity()*sizeof(unsigned));
    }
    assert(!NorthlightTransient::liveBlocks&&!NorthlightTransient::liveBytes);
    checkWindow();
    assert(!TexelWindow::stats().mapped&&!TexelWindow::stats().backing);
    NorthlightLegacyTarget gate;
    auto matches=[&]{return gate.matches(2048,2048,1,D3DUSAGE_RENDERTARGET,D3DFMT_A4R4G4B4,D3DPOOL_DEFAULT,nullptr);};
    assert(!matches());gate.promote=true;assert(matches());
    HANDLE shared=nullptr;
    assert(!gate.matches(2048,2048,1,1,D3DFMT_A4R4G4B4,D3DPOOL_DEFAULT,&shared));
    assert(!gate.matches(2048,2048,1,0,D3DFMT_A4R4G4B4,D3DPOOL_DEFAULT,nullptr));
    assert(!gate.matches(1024,1024,1,1,D3DFMT_A4R4G4B4,D3DPOOL_DEFAULT,nullptr));
    assert(!gate.matches(2048,2048,1,1,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,nullptr));
    HANDLE heap=HeapCreate(0,0,0);assert(heap);
    NorthlightMemMap::Detail::clientRuntimeHeap=heap;
    for(unsigned i=0;i<230;++i)assert(HeapAlloc(heap,0,200000));
    NorthlightMemMap::snapshot(&sink,"stage=private","",true);
    assert(sites);
    if(owner)assert(client);
    // Alternative Windows heap implementations can have a different layout.
    if(coverage&&!owner)std::puts("Unrecognized heap segments left unattributed");
    assert(HeapDestroy(heap));
    owner=client=false;NorthlightMemMap::snapshot(&sink,"stage=released","",true);assert(!owner&&!client);
    NorthlightMemMap::Detail::clientRuntimeHeap=nullptr;
    std::puts("PASS x86 shared window, eviction, teardown, site census and legacy target eligibility");
}
