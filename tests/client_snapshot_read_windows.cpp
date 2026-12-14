#include "client_snapshot_read.h"
#include "replay_mapped_read.h"
#include <vector>
#include <cassert>
#include <cstdio>
#include <thread>

static void mappedReads(DWORD page){
    assert(!NorthlightMappedRead::use(false,4096)&&!NorthlightMappedRead::use(true,511));
    if(!NorthlightMappedRead::available())return;
    assert(NorthlightMappedRead::use(true,512));
    for(auto flags:{PAGE_READWRITE,PAGE_READWRITE|PAGE_WRITECOMBINE}){
        auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*3,MEM_RESERVE|MEM_COMMIT,flags));
        assert(allocation);
        assert(VirtualFree(allocation,page,MEM_DECOMMIT)&&VirtualFree(allocation+2*page,page,MEM_DECOMMIT));
        auto* data=allocation+page;
        std::vector<unsigned char> expected(page),copy(page+64);
        for(unsigned i=0;i<page;++i)expected[i]=static_cast<unsigned char>((i>>5)^i^0xa3);
        std::memcpy(data,expected.data(),page);
        for(unsigned i=0;i<64;++i)for(unsigned j=0;j<64;++j){
            std::fill(copy.begin(),copy.end(),0x77);
            const auto n=page-i-j;
            auto* destination=copy.data()+j;
            NorthlightMappedRead::stream(destination,data+i,n);
            assert(!std::memcmp(destination,expected.data()+i,n));
            assert(!j||destination[-1]==0x77);
            assert(destination[n]==0x77);
        }
        assert(VirtualFree(allocation,0,MEM_RELEASE));
    }
    std::puts("PASS exact streamed copies with protected edges, cacheable and write-combined memory");
}

static void pageChecks(DWORD page){
    using namespace NorthlightClientSnapshot;
    constexpr unsigned count=48;
    auto* p=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*count,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    assert(p&&page==4096);
    PageHints hints;
    const auto start=reinterpret_cast<std::uintptr_t>(p);
    unsigned char value=0;
    {
        Scope warm(&hints);
        for(unsigned i=0;i<count;++i){
            p[i*page]=static_cast<unsigned char>(i+1);
            assert(Scope::read(start+i*page,&value,1)&&value==i+1);
            assert(Scope::read(start+i*page,&value,1)&&value==i+1);
        }
        assert(hints.count==count);
        Scope nested(&hints);
        assert(Scope::read(start,&value,1)&&value==1&&hints.count==count);
    }
    p[0]=77;
    DWORD old=0;
    assert(VirtualProtect(p+3*page,page,PAGE_NOACCESS,&old));
    assert(VirtualProtect(p+4*page,page,PAGE_READWRITE|PAGE_GUARD,&old));
    assert(VirtualFree(p+5*page,page,MEM_DECOMMIT));
    assert(VirtualProtect(p+6*page,page,PAGE_READONLY,&old));
    if(hints.check()){
        assert(PageHints::readable(hints.entries[0].VirtualAttributes));
        for(unsigned i=3;i<6;++i)assert(!PageHints::readable(hints.entries[i].VirtualAttributes));
        assert(PageHints::readable(hints.entries[6].VirtualAttributes));
    }
    {
        Scope refresh(&hints);
        assert(!hints.count&&Scope::read(start,&value,1)&&value==77);
        for(unsigned i=3;i<6;++i)assert(!Scope::read(start+i*page,&value,1)&&value==77);
        assert(Scope::read(start+6*page,&value,1)&&value==7);
        // Working-set queries must never consume the client's guard page.
        MEMORY_BASIC_INFORMATION memory{};
        assert(VirtualQuery(p+4*page,&memory,sizeof memory)&&(memory.Protect&PAGE_GUARD));
        assert(VirtualFree(p+7*page,page,MEM_DECOMMIT));
        assert(!Scope::read(start+7*page,&value,1)&&value==7);
        assert(hints.count==2);
    }
    assert(VirtualFree(p,0,MEM_RELEASE));
    std::puts("PASS batch checks refresh live input pages and reject inaccessible, guarded or released hints");
}

int main(){
    using namespace NorthlightClientSnapshot;
    SYSTEM_INFO info{};GetSystemInfo(&info);
    const auto page=info.dwPageSize;
    mappedReads(page);
    pageChecks(page);
    // Nine distinct pages with the same initial hash. A full probe must
    // still read the ninth page through Windows, without aliasing a hit.
    {
        constexpr unsigned span=10*2048;
        auto* reserve=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*span,MEM_RESERVE,PAGE_NOACCESS));
        assert(reserve);
        const auto first=reinterpret_cast<std::uintptr_t>(reserve)>>12;
        unsigned char* slots[9]{};
        for(unsigned i=0;i<9;++i){
            const auto group=(first>>11)+i+1;
            const auto offset=((group<<11)|(group&2047))-first;
            assert(offset<span);
            slots[i]=static_cast<unsigned char*>(VirtualAlloc(reserve+offset*page,page,MEM_COMMIT,PAGE_READWRITE));
            assert(slots[i]);
        }
        PageHints hints;
        {
            Scope scope(&hints);
            for(unsigned k=0;k<4;++k)for(unsigned i=0;i<9;++i){
                *slots[i]=static_cast<unsigned char>(i+7*k);
                unsigned char value=0;
                assert(Scope::read(reinterpret_cast<std::uintptr_t>(slots[i]),&value,1)&&value==i+7*k);
            }
            assert(hints.count==8);
            assert(VirtualFree(slots[0],page,MEM_DECOMMIT));
            unsigned char value=99;
            assert(!Scope::read(reinterpret_cast<std::uintptr_t>(slots[0]),&value,1)&&value==99);
            assert(Scope::read(reinterpret_cast<std::uintptr_t>(slots[7]),&value,1)&&value==28);
            assert(hints.count==8);
        }
        assert(VirtualFree(reserve,0,MEM_RELEASE));
    }
    std::puts("PASS colliding page hints, saturation, decommit and live changes");
    auto* p=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*3,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    assert(p&&page>=4096&&!active);
    const auto start=reinterpret_cast<std::uintptr_t>(p);
    unsigned char bytes[4096]{};
    for(unsigned i=0;i<page*3;++i)p[i]=static_cast<unsigned char>(i*31);
    assert(Scope::read(start,bytes,8)&&!std::memcmp(bytes,p,8));
    {
        Scope outer;
        assert(active==&outer);
        std::thread other([]{assert(!active);Scope local;assert(active==&local);});
        other.join();
        for(unsigned n=1;n<=sizeof bytes;++n){
            auto offset=page-n/2;
            assert(Scope::read(start+offset,bytes,n));
            assert(!std::memcmp(bytes,p+offset,n));
        }
        // Every observation must see current data, even in a nested scope.
        p[1]=7;
        {Scope inner;assert(active==&inner&&Scope::read(start+1,bytes,1)&&bytes[0]==7);}
        p[1]=91;
        assert(active==&outer&&Scope::read(start+1,bytes,1)&&bytes[0]==91);
        DWORD old=0;
        assert(VirtualProtect(p+page,page,PAGE_NOACCESS,&old));
        // A region may change behind the producer. Do not publish a prefix.
        std::memset(bytes,0x33,sizeof bytes);
        assert(!Scope::read(start+page-1,bytes,128));
        assert(!Scope::read(start+page-512,bytes,sizeof bytes));
        assert(!Scope::read(start+page+8,bytes,4));
        for(auto v:bytes)assert(v==0x33);
        assert(Scope::read(start+page-64,bytes,64));
        assert(VirtualFree(p+2*page,page,MEM_DECOMMIT));
        assert(!Scope::read(start+2*page,bytes,4));
        assert(VirtualProtect(p+page,page,PAGE_READONLY,&old));
        assert(Scope::read(start+page,bytes,4)&&!std::memcmp(bytes,p+page,4));
    }
    assert(!active&&VirtualFree(p,0,MEM_RELEASE));
    {Scope next;assert(!Scope::read(start,bytes,64));}
    std::puts("PASS x86 snapshot values, sizes, nested and thread scopes, concurrent permission changes and decommit");
}
