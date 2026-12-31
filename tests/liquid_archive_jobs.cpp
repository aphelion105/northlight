// Use the same binary archive and loader for the tile, archive and medium checks.
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <mutex>
#include <new>
#include <type_traits>
#include "region_retry.h"
#include "../miniz/miniz_tinfl.h"

namespace {
enum class Fault {None,Start,Worker,Allocation,Hold};
Fault fault;
std::function<void()> resume;
unsigned jobs,allocations;
unsigned decodes=0;
size_t decodeTile(void* out,size_t bytes,const void* source,size_t size,int flags){
    ++decodes;
    return tinfl_decompress_mem_to_mem(out,bytes,source,size,flags);
}
bool countAllocations;
uint64_t clockMs=100;
auto testNow(){return std::chrono::steady_clock::time_point(std::chrono::milliseconds(clockMs));}
uint64_t GetTickCount64(){return clockMs;}
template<class Task> auto launchJob(std::launch policy,Task task){
    assert(policy==std::launch::async);
    ++jobs;
    if(fault==Fault::Start)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    if(fault==Fault::Allocation)throw std::bad_alloc();
    if(fault==Fault::Hold){
        assert(!resume);
        auto promise=std::make_shared<std::promise<std::invoke_result_t<Task>>>();
        resume=[promise,task=std::move(task)]{promise->set_value(task());};
        return promise->get_future();
    }
    std::promise<std::invoke_result_t<Task>> result;
    if(fault==Fault::Worker)result.set_exception(std::make_exception_ptr(std::bad_alloc()));
    else result.set_value(task());
    return result.get_future();
}
}

void* operator new(std::size_t n){
    allocations+=countAllocations;
    if(auto* p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}

#include "liquid_job_types.inc"

namespace nlvk {
enum class Family {Tideglass};
struct CpuFamilyScope {explicit CpuFamilyScope(Family){}};
struct FrameState {bool camera=true;char map[64]="fixture";float position[3]={1,1,10};};
}

namespace {
using Tiles=NorthlightLiquidArchive::LiquidTiles;
std::filesystem::path layerDir,archiveFile;
std::mutex hostLock;
struct Device {struct {
#include "liquid_job_archive.inc"
} host;};
void SetThreadPriority(int,int){}
int GetCurrentThread(){return 0;}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=-1;
void logf(const char*,...){}
#include "liquid_job_poll.inc"
struct Proxy {
#include "liquid_job_proxy.inc"
};

bool loaded(Tiles& tiles,const char* map="fixture",float expected=5){
    float depth=0;
    const float eye[]={1,1,10};
    tiles.sample(map,eye,depth);
    return tiles.sample(map,eye,depth)==1&&depth==expected;
}
bool recovery(unsigned stage,Fault failure){
    Device dev;
    auto& host=dev.host.underwaterArchive;
    auto& tiles=host.tiles;
    if(stage!=0){assert(!tideglassLiquidArchive(&dev));assert(tideglassLiquidArchive(&dev)==&tiles);}
    if(stage==2)assert(loaded(tiles));
    const auto poll=[&]{
        if(stage==0)return tideglassLiquidArchive(&dev);
        if(stage==1)return loaded(tiles)?&tiles:nullptr;
        return tideglassLiquidMedia(&dev,{})?&tiles:nullptr;
    };
    jobs=0;fault=failure;
    poll();poll();
    fault=Fault::None;clockMs+=999;
    poll();const auto early=jobs;
    ++clockMs;
    poll();
    const bool ready=poll()&&loaded(tiles);
    const auto expected=stage==0?3u:2u; // Opening the archive also needs one tile load.
    std::printf("LIQUID_RECOVERY stage=%u failure=%u early=%u jobs=%u ready=%d\n",stage,unsigned(failure),early,jobs,ready);
    return early==1&&jobs==expected&&ready;
}
bool proxyRecovery(Fault failure){
    Proxy proxy;
    const auto directory=archiveFile.parent_path();
    fault=failure;jobs=0;
    try {proxy.supply(directory);proxy.supply(directory);}
    catch(const std::exception&){fault=Fault::None;std::puts("LIQUID_PROXY exception escaped");return false;}
    fault=Fault::None;clockMs+=999;
    proxy.supply(directory);
    const auto early=jobs;
    ++clockMs;
    proxy.supply(directory);proxy.supply(directory);
    const bool ready=loaded(proxy.tiles);
    std::printf("LIQUID_PROXY failure=%u early=%u jobs=%u ready=%d\n",unsigned(failure),early,jobs,ready);
    return early==1&&jobs==3&&ready;
}
bool windowIdentity(){
    Tiles tiles;
    assert(tiles.open(archiveFile)&&loaded(tiles));
    const auto start=jobs;
    const auto first=tiles.window.cells;
    float depth=0;
    const float bad[]={std::numeric_limits<float>::quiet_NaN(),1,10},eye[]={1,1,10};
    tiles.sample("other",bad,depth);
    const bool hidden=!tiles.window.cells;
    assert(loaded(tiles,"Fixture"));
    // The camera is back before the queued region was polled.
    tiles.sample("other",eye,depth);
    const bool same=tiles.sample("fixture",eye,depth)==1&&depth==5&&tiles.window.cells==first;
    const auto issued=jobs-start;
    assert(loaded(tiles,"other",9));
    const std::string missing(47,'A');
    tiles.sample(missing,eye,depth);
    const auto before=jobs;
    allocations=0;countAllocations=true;
    for(unsigned i=0;i<256;++i)assert(!tiles.sample(missing,eye,depth));
    countAllocations=false;
    std::printf("LIQUID_WINDOW hidden=%d returned=%d requests=%u warmAllocations=%u\n",hidden,same,issued,allocations);
    return hidden&&same&&issued==1&&before==jobs&&!allocations;
}
bool directoryChecks(){
    Tiles tiles;
    const auto root=archiveFile.parent_path();
    const auto measure=[&](const std::filesystem::path& path){
        allocations=0;countAllocations=true;
        const bool ok=tiles.open(path);
        countAllocations=false;
        assert(ok);
        return allocations;
    };
    const auto longNames=measure(root/"long.bin");
    const std::string name(63,'M');
    Tiles moved=std::move(tiles);
    assert(loaded(moved,name.c_str()));
    tiles=std::move(moved);
    const auto dense=measure(root/"dense.bin"),small=measure(root/"unsorted.bin");
    std::printf("LIQUID_DIRECTORY records=4096 allocations=%u long=%u small=%u\n",dense,longNames,small);
    assert(loaded(tiles));
    const auto first=tiles.window.cells;
    for(auto invalid:{"duplicate.bin","trailing.bin","short.bin"})
        assert(!tiles.open(root/invalid)&&loaded(tiles)&&tiles.window.cells==first);
    const float h=1-1600.f/3;
    assert(tiles.window.sample(1,h,10,true).surface==16);
    assert(tiles.window.sample(h,1,10,true).surface==17);
    return dense<=small+2&&longNames<=small+2;
}
bool boundary(){
    Tiles tiles;
    assert(tiles.open(archiveFile.parent_path()/"dense.bin"));
    const auto visit=[&](int x,int y,const char* map="fixture"){
        const float eye[]={(31.5f-y)*1600/3,(31.5f-x)*1600/3,10};
        float depth=0;
        decodes=0;
        tiles.sample(map,eye,depth);
        tiles.sample(map,eye,depth);
        assert(tiles.window.cells&&tiles.window.cells->size()==9);
        return decodes;
    };
    const auto cold=visit(31,31);
    auto old=tiles.window;
    constexpr int center=31*64+31;
    const std::weak_ptr<const Tiles::Tile> overlap=old.cells->at(center);
    const std::weak_ptr<const Tiles::Tile> departed=old.cells->at(center-1);
    const auto east=visit(32,31,"FixTure");
    assert(tiles.window.cells->at(center)==overlap.lock()&&!tiles.window.cells->count(center-1));
    assert(old.sample(1,1-1600.f/3,10,true).surface==16);
    old={};
    assert(departed.expired()&&!overlap.expired());
    const auto diagonal=visit(31,32);
    assert(tiles.window.cells->at(center)==overlap.lock());
    const auto teleport=visit(40,40);
    assert(overlap.expired());
    const auto still=visit(40,40);
    // Same tile coordinates in different archives and maps must not alias.
    assert(visit(31,31)==9);
    old=tiles.window;
    assert(tiles.open(archiveFile)&&loaded(tiles));
    assert(old.cells->at(center)!=tiles.window.cells->at(center)&&loaded(tiles,"other",9));
    std::printf("LIQUID_BOUNDARY cold=%u east=%u diagonal=%u teleport=%u still=%u\n",cold,east,diagonal,teleport,still);
    return cold==9&&east==3&&diagonal==5&&teleport==9&&still==0;
}

bool readRecovery(){
    const auto path=archiveFile.parent_path()/"reads.bin";
    Tiles tiles;
    assert(tiles.open(path));
    // A worker can lose access to a valid archive after directory loading.
    std::filesystem::resize_file(path,20);
    jobs=0;
    assert(!loaded(tiles));
    const bool hidden=!tiles.window.cells;
    std::filesystem::copy_file(archiveFile.parent_path()/"unsorted.bin",path,std::filesystem::copy_options::overwrite_existing);
    clockMs+=999;
    assert(!loaded(tiles)&&jobs==1);
    ++clockMs;
    const bool restored=loaded(tiles);
    std::printf("LIQUID_READ hidden=%d restored=%d jobs=%u\n",hidden,restored,jobs);
    return hidden&&restored&&jobs==2;
}

void retryWindows(){
    Tiles tiles;
    assert(tiles.open(archiveFile));
    jobs=0;fault=Fault::Worker;
    unsigned attempts=0;
    for(unsigned delay:{1000u,2000u,4000u,8000u,8000u}){
        assert(!loaded(tiles)&&jobs==++attempts);
        clockMs+=delay-1;
        assert(!loaded(tiles)&&jobs==attempts);
        ++clockMs;
    }
    fault=Fault::None;
    assert(loaded(tiles)&&jobs==attempts+1);
    // A different key can load immediately, even during a failed request's delay.
    fault=Fault::Start;
    assert(!loaded(tiles,"other",9));
    fault=Fault::None;
    assert(loaded(tiles)&&jobs==attempts+2);
    assert(tiles.open(archiveFile)&&loaded(tiles,"other",9));
    Device missing;
    const auto path=layerDir;
    layerDir=path/"absent"/"layer";
    jobs=0;
    assert(!tideglassLiquidArchive(&missing));
    for(unsigned i=0;i<5;++i){
        clockMs+=16000;
        assert(tideglassLiquidArchive(&missing)&&jobs==1);
    }
    layerDir=path;
}
void lateGrid(){
    Device dev;
    auto& host=dev.host.underwaterArchive;
    assert(!tideglassLiquidArchive(&dev)&&tideglassLiquidArchive(&dev)==&host.tiles);
    assert(loaded(host.tiles));
    fault=Fault::Hold;
    assert(!tideglassLiquidMedia(&dev,{})&&resume);
    fault=Fault::None;
    // A replacement on the same map has a different immutable window.
    assert(host.tiles.open(archiveFile)&&loaded(host.tiles));
    const auto before=jobs;
    assert(!tideglassLiquidMedia(&dev,{})&&jobs==before);
    resume();resume={};
    assert(!tideglassLiquidMedia(&dev,{})&&jobs==before+1);
    const auto grid=tideglassLiquidMedia(&dev,{});
    assert(grid&&!grid->texels.empty()&&grid==tideglassLiquidMedia(&dev,{})&&jobs==before+1);
    // A failed refresh retains the last valid grid, but never across maps.
    assert(host.tiles.open(archiveFile)&&loaded(host.tiles));
    fault=Fault::Worker;
    assert(tideglassLiquidMedia(&dev,{})==grid);
    assert(tideglassLiquidMedia(&dev,{})==grid);
    fault=Fault::None;
    nlvk::FrameState next;
    std::strcpy(next.map,"other");
    assert(!tideglassLiquidMedia(&dev,next));
    assert(!tideglassLiquidMedia(&dev,next));
    const auto replacement=tideglassLiquidMedia(&dev,next);
    assert(replacement&&replacement!=grid&&replacement->texels!=grid->texels);
}
}
int main(int argc,char** argv){
    assert(argc==2);
    archiveFile=argv[1];layerDir=archiveFile.parent_path()/"layer";
    bool ok=directoryChecks();
    ok&=boundary();
    ok&=readRecovery();
    ok&=windowIdentity();
    for(unsigned stage=0;stage<3;++stage)
        for(auto failure:{Fault::Start,Fault::Worker,Fault::Allocation})ok&=recovery(stage,failure);
    for(auto failure:{Fault::Start,Fault::Worker,Fault::Allocation})ok&=proxyRecovery(failure);
    retryWindows();
    lateGrid();
    std::puts("LIQUID_TRANSITIONS delay=1,2,4,8,8 staleGrid=discarded inactiveArchive=stable");
    return ok?0:1;
}
