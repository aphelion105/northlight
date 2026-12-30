#include "region_retry.h"
#include "utf8_path.h"
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <stdexcept>
#include <vector>
#include "celestial_warmup.inc"

namespace nlvk {
enum class Family {Sky};
struct AoSettings {int skyCloudCoverage=32;};
struct FrameState {
    struct {bool valid=true;float density=1;} cloudBands;
    struct Weather {unsigned frameSerial=1;} cloudWeather;
    float position[3]{},storm=0;
    const char* map="Azeroth";
};
}
namespace NorthlightCloudAppearance {float coverage(float d,float,float){return d;}}
namespace NorthlightX64World {
struct StockCloudCover {float update(nlvk::FrameState::Weather,const char*){return 0;}};
}
namespace {
uint64_t clockMs=100;
uint64_t GetTickCount64(){return clockMs;}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=0,VK_FORMAT_B8G8R8A8_UNORM=1,VK_FORMAT_R8G8B8A8_UNORM=2;
int GetCurrentThread(){return 0;}
void SetThreadPriority(int,int){}
using VkCommandBuffer=unsigned;
struct HostImmutableTexture {bool usable=false;unsigned view=0;bool tried=false;};
using HostTexture=HostImmutableTexture;
struct HostFrame {struct {int colorFormat=VK_FORMAT_B8G8R8A8_UNORM;} world;};
struct HostPass {float (*rows)[4]=nullptr;int rowCount=0;HostImmutableTexture textures[6];};
std::mutex hostLock;
namespace NorthlightCelestialDisc {
struct Texture {unsigned width=4,height=4;std::vector<uint8_t> rgba{4,4,4,4};};
}
struct Device {
    struct {
#include "cloud_volume_state.inc"
    } host;
};
enum class Fault {Launch,Bake,Allocate,Throw,Missing,None};
Fault fault=Fault::None;
unsigned launches=0,bakes[2]{},allocations[2]{};
bool holdLaunch=false;
std::function<void()> pending;
template<class Work> auto launch(std::launch,Work work){
    if(++launches==2&&fault==Fault::Launch)throw std::runtime_error("controlled launch failure");
    std::packaged_task<decltype(work())()> task(std::move(work));
    auto result=task.get_future();
    if(holdLaunch){
        assert(!pending);
        pending=[held=std::make_shared<decltype(task)>(std::move(task))]{(*held)();};
    }else task();
    return result;
}
namespace CloudNoise {
std::vector<std::vector<uint8_t>> VolumeLevels(int size,bool shape){
    ++bakes[!shape];
    if(!shape&&fault==Fault::Bake)throw std::runtime_error("controlled noise failure");
    return {{uint8_t(size)}};
}
}
const char* layerDir="layer";
void logf(const char*,...){}
namespace NorthlightCelestialDisc {
unsigned reads[2]{},rims=0,halves=0;
bool loadTexture(const std::string& path,Texture&){
    ++reads[path.find("moon.fct")!=std::string::npos];
    return fault!=Fault::Missing;
}
void softenMoonRim(Texture&){++rims;}
Texture halve(const Texture& source){
    if(fault==Fault::Bake)throw std::bad_alloc();
    ++halves;
    Texture result;
    result.width=result.height=source.width/2;
    result.rgba[0]=uint8_t(result.width);
    return result;
}
}
bool hostCreateImmutable(Device*,HostImmutableTexture& image,const uint8_t* const* pixels,uint32_t count,
                         uint32_t size,uint32_t,uint32_t,int,int,bool){
    assert(!image.usable&&count==(size==4?3u:1u));
    for(unsigned i=0;i<count;++i)assert(pixels[i][0]==(size>>i));
    image.tried=true;
    if(size!=4)++allocations[size==32];
    if(size!=64&&fault==Fault::Allocate)return false;
    if(size!=64&&fault==Fault::Throw)throw std::bad_alloc();
    image.usable=true;image.view=size;
    return true;
}
void hostFreeImmutable(Device*,HostImmutableTexture& image){assert(!image.usable);image={};}
HostImmutableTexture hostImmutableTexture(Device*,VkCommandBuffer,HostImmutableTexture image,nlvk::Family,const char*){
    return image.usable?image:HostImmutableTexture{};
}
#include "cloud_volume_inputs.inc"

bool recover(Fault once){
    Device dev;
    HostFrame frame;
    HostPass pass;
    float rows[169][4]{};
    launches=0;
    bakes[0]=bakes[1]=allocations[0]=allocations[1]=0;
    const auto prepare=[&]{return skyCloudVolumeInputs(&dev,0,frame,{},{},0,pass,rows);};
    fault=once;
    frame.world.colorFormat=0;
    assert(!prepare()&&!launches);
    frame.world.colorFormat=VK_FORMAT_B8G8R8A8_UNORM;
    assert(!prepare()&&!pass.textures[2].view&&!pass.textures[5].view);
    const auto attempts=launches;
    fault=Fault::None;
    for(unsigned i=0;i<60;++i)assert(!prepare()&&launches==attempts);
    clockMs+=1000;
    if(!prepare())return false;
    assert(pass.textures[2].view==64&&pass.textures[5].view==32);
    assert(prepare()&&bakes[0]==1&&allocations[0]==1);
    assert(allocations[1]==(once==Fault::Allocate||once==Fault::Throw?2u:1u));
    for(auto& job:dev.host.skyCloudVolume.generation)assert(!job.valid());
    return bakes[1]==(once==Fault::Bake?2u:1u);
}
bool recoverArtwork(Fault once){
    Device dev;
    using NorthlightCelestialDisc::reads;
    reads[0]=reads[1]=0;
    launches=once==Fault::Launch?1u:0u;
    unsigned width=0;
    fault=once;
    try {assert(!loadCelestialArt(&dev,0,0,width).view);}
    catch(const std::bad_alloc&){return false;}
    fault=Fault::None;
    assert(loadCelestialArt(&dev,0,1,width).view&&width==4);
    for(unsigned i=0;i<60;++i)assert(!loadCelestialArt(&dev,0,0,width).view);
    assert(reads[0]==(once==Fault::Launch?0u:1u));
    clockMs+=1000;
    const bool ready=loadCelestialArt(&dev,0,0,width).view!=0;
    if(once==Fault::Missing)return !ready&&reads[0]==1;
    if(!ready)return false;
    assert(width==4&&loadCelestialArt(&dev,0,0,width).view);
    assert(loadCelestialArt(&dev,0,1,width).view);
    assert(!dev.host.celestialLevels[0].valid()&&!dev.host.celestialLevels[1].valid());
    return reads[0]==(once==Fault::Bake?2u:1u)&&reads[1]==1;
}
bool delayedArtwork(){
    Device dev;
    using NorthlightCelestialDisc::reads;
    reads[0]=reads[1]=launches=0;
    NorthlightCelestialDisc::halves=NorthlightCelestialDisc::rims=0;
    fault=Fault::None;
    unsigned width=99;
    holdLaunch=true;
    const auto first=loadCelestialArt(&dev,0,0,width);
    holdLaunch=false;
    if(first.view||width||reads[0]||!pending)return false;
    for(unsigned i=0;i<60;++i)assert(!loadCelestialArt(&dev,0,0,width).view);
    assert(!reads[0]&&launches==1);
    assert(loadCelestialArt(&dev,0,1,width).view&&reads[1]==1);
    assert(NorthlightCelestialDisc::rims==1&&NorthlightCelestialDisc::halves==2);
    pending();
    pending={};
    assert(NorthlightCelestialDisc::rims==1&&NorthlightCelestialDisc::halves==4);
    return loadCelestialArt(&dev,0,0,width).view&&width==4&&reads[0]==1&&launches==2;
}
void suppression(){
    SkyTexturesState sky;
    auto& gate=sky.celestialWarmup;
    gate.record(1,0,0); // A sky-layer pass alone cannot replace a billboard.
    gate.record(2,3,0); // Neither pending art nor a glare-only fallback replaces a disc.
    for(int i=-1;i<=4;++i)assert(!gate.suppress(i,2,true)&&!gate.suppress(i,3,true));
    gate.record(3,3,1);
    assert(gate.suppress(0,4,true)&&gate.suppress(3,4,true));
    assert(!gate.suppress(1,4,true)&&!gate.suppress(2,4,true)&&!gate.suppress(4,4,true));
    assert(!gate.suppress(-1,4,true)&&!gate.suppress(0,4,false));
    gate.record(4,2,2);
    assert(gate.suppress(1,5,true)&&gate.suppress(2,5,true)&&gate.suppress(4,5,true));
    assert(gate.suppress(-1,5,true)&&!gate.suppress(0,5,true)&&!gate.suppress(3,5,true));
    assert(!gate.suppress(1,6,true));
}
}
int main(){
    const bool reused=recover(Fault::Throw);
    const bool launchRetry=recover(Fault::Launch),bakeRetry=recover(Fault::Bake),imageRetry=recover(Fault::Allocate);
    std::printf("Volume cloud recovery launch=%d bake=%d image=%d reused=%d\n",launchRetry,bakeRetry,imageRetry,reused);
    const bool artRetry=recoverArtwork(Fault::Allocate),artThrow=recoverArtwork(Fault::Throw);
    assert(recoverArtwork(Fault::Missing));
    assert(recoverArtwork(Fault::Launch));
    assert(recoverArtwork(Fault::Bake));
    suppression();
    std::printf("Celestial recovery image=%d exception=%d\n",artRetry,artThrow);
    const bool delayed=delayedArtwork();
    std::printf("Celestial deferred read and single active job per body=%d\n",delayed);
    return launchRetry&&bakeRetry&&imageRetry&&reused&&artRetry&&artThrow&&delayed?0:1;
}
