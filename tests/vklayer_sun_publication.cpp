// Real cascade planning, recording and submission. Only the GPU targets and raster calls are simulated.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "static_sun_cascades.h"
#include "temporal_history.h"
#include <cstdio>
#include <memory>
#include <optional>
#include <unordered_map>

namespace nlvk {
namespace static_mirror {struct DeviceArena {unsigned faceCount=1;};}
struct FrameState {
    uint64_t serial=0;
    float position[3]{},inverseView[16]{},lightDirection[3]={-.3f,0,.954f};
    const char* map="A";
};
struct AoSettings {
    bool skyParity=true,staticShadowFar=true,actorShadows=false;
    unsigned staticShadows=100;
    struct {
        unsigned pivotCorrection=0,directionSteps=512,nearInterval=8,farInterval=32,resolution=1024;
        uint32_t sunMapSize()const{return (resolution==512u||resolution==1024u||resolution==2048u||resolution==4096u)?resolution:1024u;}
    } shadow;
};
struct SkyFrame {
    bool valid=false,sourceActive[2]={true,true};
    float sourceDirections[2][3]={{-.3f,0,.954f},{.3f,0,.954f}},sourceWeights[2]={.5f,.5f};
};
enum class Family {Shadows};
struct CpuFamilyScope {explicit CpuFamilyScope(Family){}};
}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
using nlvk::static_mirror::DeviceArena;
using Casters=std::shared_ptr<const DeviceArena>;
struct Device;
struct OpenPass {};
struct HostTarget {const char* name=nullptr;};
struct Frame {
    struct {struct {VkCommandBuffer owner{};VkImageView color=1,depth=2;VkImage depthImage=3;unsigned w=16,h=16;} key;
            VkImage colorImage=4;} world;
    VkFramebuffer sourceFramebuffer=5;
    VkRenderPass sourcePass=6;
    uint64_t skippedHistoryFrame=0;
    HostTarget targets[20]{};
};
#include "sun_device.inc"

std::mutex hostLock;
std::atomic<unsigned> presents{1};
uint32_t sunClockMs(){return 1000;}
void logf(const char*,...){}
void logSunFade(const char*,const nlvk::SunFade&,NorthlightGI::Vec3){}
bool actorSelfPosition(Device*,unsigned,float (&)[3]){return false;}
struct ActorCpuTimer {};
template<class... Args> void drawSunActors(Args&&...){}

struct Device {
    HostState host;
    VkDevice handle{};
    PFN_vkGetSemaphoreCounterValue GetSemaphoreCounterValue=nullptr;
    PFN_vkGetSemaphoreCounterValueKHR GetSemaphoreCounterValueKHR=nullptr;
    VkResult CreateSemaphore(VkDevice,const VkSemaphoreCreateInfo*,const VkAllocationCallbacks*,VkSemaphore*){
        return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    Casters models,regional,terrain;
    bool failConversion=false;
    Device(){host.temporal.configure(1,1,false);}
};
Casters staticSunNearCasters(Device* d,const nlvk::FrameState&){return d->models;}
Casters staticSunFarCasters(Device* d,const nlvk::FrameState&,float){return d->regional;}
Casters staticSunTerrainCasters(Device* d,const nlvk::FrameState&){return d->terrain;}
const HostTarget* hostTarget(Device*,HostFrame& frame,const char* name,unsigned,unsigned,VkFormat){
    for(auto& t:frame.targets)if(!t.name||!std::strcmp(t.name,name)){t.name=name;return &t;}
    std::abort();
}
const HostTarget* hostDeviceTarget(Device*,HostTarget& t,unsigned,unsigned,VkFormat,bool* created=nullptr){
    if(!t.name){t.name="shared";if(created)*created=true;}
    return &t;
}
const HostTarget* hostExistingTarget(HostFrame& frame,const char* name,unsigned,unsigned,VkFormat){
    for(const auto& t:frame.targets)if(t.name&&!std::strcmp(t.name,name))return &t;
    return nullptr;
}
const HostTarget* convertSunMap(Device* d,VkCommandBuffer,HostFrame& frame,const HostTarget&,const char* name,
                                const char*,const HostTarget* =nullptr,const HostTarget* dest=nullptr){
    if(d->failConversion&&!std::strcmp(name,"static moon far map d3d9"))return nullptr;
    return dest?dest:hostTarget(d,frame,name,1,1,VK_FORMAT_R32_SFLOAT);
}

unsigned failures=0;
#define CHECK(expr) do{if(!(expr)){std::printf("FAIL line %u: %s\n",__LINE__,#expr);++failures;}}while(0)
struct Primary {
    HostFrame frame;
    bool oneTime=true,failMoon=false,failFar=false,farRequested=true;
    unsigned closeDraws=0,farDraws=0;
    StaticSunFrame output;
    nlvk::FrameState state;
    nlvk::SkyFrame sky;
    VkCommandBuffer handle(){return reinterpret_cast<VkCommandBuffer>(this);}
    void draw(Device& d);
    void discard(Device& d){
        const auto cb=handle();
        d.host.temporal.discard(1,&cb);
        frame.staticMirrorPins.clear();
    }
    void submit(Device& d,bool success=true){
        const auto result=success?VK_SUCCESS:VK_ERROR_OUT_OF_HOST_MEMORY;
        const VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        const auto submitted=d.host.temporal.submit(hostLock,reinterpret_cast<VkQueue>(&d),1,&info,
            [&](VkCommandBuffer cb){return cb==handle();},[&](uint32_t,const VkSubmitInfo*){return result;},
            [](uint64_t){},[](VkCommandBuffer){});
        CHECK(submitted==result);
        if(success)frame.staticMirrorPins.clear();
    }
};
Primary* replayListOf(VkCommandBuffer cb){return reinterpret_cast<Primary*>(cb);}
bool rasterStaticSun(Device* d,VkCommandBuffer cb,HostFrame&,const DeviceArena& arena,const HostTarget&,
                     const SunRasterRows&,const char* name,bool=false){
    auto& p=*replayListOf(cb);
    if(&arena==d->models.get())++p.closeDraws;else ++p.farDraws;
    if(p.failFar&&std::strstr(name,"moon far"))return false;
    return !p.failMoon||!std::strstr(name,"moon");
}
#include "sun_draw.inc"
void Primary::draw(Device& d){
    frame.world.key.owner=handle();
    ++state.serial;
    closeDraws=farDraws=0;output={};
    ActorCpuTimer timer;
    nlvk::AoSettings settings;
    settings.staticShadowFar=farRequested;
    CHECK(drawStaticSun(&d,handle(),frame,{},state,settings,sky,output,timer));
    CHECK(output.sources[0].mapsReady);
}

int main(){
    DeviceArena local,regional,terrain;
    // Independent lifetime tokens even when a new arena occupies exactly the same address.
    const auto at=[](const DeviceArena& arena){return Casters(&arena,[](const DeviceArena*){});};
    std::optional<Device> devices[5];
    const auto start=[&](unsigned index,bool shared=false)->Device&{
        auto& d=devices[index].emplace();
        d.models=at(local);d.regional=at(regional);d.terrain=at(terrain);
        d.host.worldQueues.enabled=shared;
        return d;
    };
    {
        Primary a;
        a.draw(start(0));a.submit(*devices[0]);
        a.frame=HostFrame{};
        a.draw(start(0));
        CHECK(a.closeDraws==1&&a.farDraws==2); // same Device, HostFrame and arena addresses
        a.submit(*devices[0]);
    }
    {
        auto& d=start(1);
        Primary a;
        a.draw(d);a.submit(d);
        a.draw(d);CHECK(!a.closeDraws&&!a.farDraws);a.submit(d);
        a.frame=HostFrame{};a.draw(d);
        CHECK(a.closeDraws==1&&a.farDraws==2);a.submit(d);
        std::weak_ptr<const DeviceArena> retired=d.models;
        d.models=at(local);CHECK(retired.expired());
        a.draw(d);CHECK(a.closeDraws==1&&!a.farDraws);a.submit(d);
        d.terrain=at(terrain);
        a.draw(d);CHECK(!a.closeDraws&&a.farDraws==2);a.submit(d);
        d.regional=at(regional);
        a.draw(d);CHECK(!a.closeDraws&&a.farDraws==2);a.submit(d);
    }
    {
        auto& d=start(2,true);
        Primary a,b;
        a.draw(d);a.discard(d);
        a.draw(d);CHECK(a.closeDraws==1&&a.farDraws==2);
        a.submit(d,false);CHECK(d.host.temporal.owner.load()==a.handle());
        b.draw(d);CHECK(b.closeDraws==1&&b.farDraws==2);
        CHECK(b.output.sources[0].farMap!=a.output.sources[0].farMap);
        b.submit(d);a.submit(d); // retry succeeds
        a.draw(d);CHECK(!a.closeDraws&&!a.farDraws);a.submit(d);
        b.draw(d);CHECK(b.closeDraws==1&&!b.farDraws);b.submit(d);
        b.oneTime=false;b.draw(d);
        CHECK(b.closeDraws==1&&b.farDraws==2&&b.output.sources[0].farMap!=&d.host.sunFar[1][0]);
        b.submit(d);b.oneTime=true;
        b.draw(d);CHECK(!b.closeDraws&&!b.farDraws);b.submit(d);
    }
    {
        auto& d=start(3,true);
        Primary a;
        a.draw(d);a.submit(d);
        a.state.lightDirection[0]=-.302f;
        a.draw(d);CHECK(a.output.sources[0].fading[0]);a.submit(d,false);a.discard(d);
        a.state.lightDirection[0]=-.3f;
        a.draw(d);CHECK(!a.closeDraws&&!a.farDraws&&!a.output.sources[0].fading[0]);a.submit(d);
    }
    {
        auto& d=start(4,true);
        Primary a;
        a.sky.valid=true;
        auto& gate=d.host.temporal.shadows;
        bool explicitTerrain=false;
        const auto request=[&]{return gate.begin({explicitTerrain,nlvk::ShadowHandoff::Native},{true,40});};
        const auto covered=[&](bool actors,bool applied=true,bool farActors=true){
            a.output.visibility=a.output.sources[0].nearMap;
            a.output.sources[0].actorCoverage=true;
            a.output.sources[1].actorCoverage=actors;
            for(unsigned i=0;i<2;++i){
                auto& source=a.output.sources[i];
                if(!source.mapsReady)continue;
                if(!i||farActors)source.farActors=source.farMap;
                CHECK(drawSunStaticVisibility(&d,a.handle(),a.frame,a.state,{},HostTarget{},i,source,nullptr,HostTarget{},1));
            }
            a.output.stageReplacement(request(),applied);
        };
        const auto native=[&]{return !gate.hideTerrain()&&gate.blob()==nlvk::ShadowHandoff::Native;};
        a.draw(d);covered(true);CHECK(native());
        a.submit(d,false);CHECK(native());
        a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        a.sky.sourceDirections[0][0]=-.302f;a.sky.sourceDirections[1][0]=.302f;
        a.failMoon=true;a.draw(d);
        CHECK(a.output.sources[0].fading[0]&&!a.output.sources[1].mapsReady);
        covered(true);a.submit(d);CHECK(native());
        a.failMoon=false;a.draw(d);
        CHECK(a.output.sources[0].fading[0]&&a.output.sources[1].mapsReady&&!a.output.sources[1].fading[0]);
        covered(false);a.submit(d);
        CHECK(gate.hideTerrain()&&gate.blob()==nlvk::ShadowHandoff::Native);
        a.draw(d);covered(true,false);a.submit(d);CHECK(native());
        a.draw(d);covered(true);a.discard(d);CHECK(native());
        a.draw(d);covered(true);request();a.submit(d);CHECK(native()); // a newer world superseded this recording
        a.draw(d);a.output.stageReplacement(request(),true);a.submit(d);CHECK(native()); // no receiver
        a.draw(d);covered(true);a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        d.failConversion=true;
        a.draw(d);covered(true);a.submit(d);CHECK(native()); // lit far fallback while near visibility succeeds
        d.failConversion=false;
        a.draw(d);covered(true,true,false);a.submit(d);
        CHECK(gate.hideTerrain()&&gate.blob()==nlvk::ShadowHandoff::Native); // missing moon actor replay
        a.failFar=true;d.regional=at(regional);
        a.draw(d);CHECK(a.output.sources[1].mapsReady&&!a.output.sources[1].farMap);
        covered(true);a.submit(d);CHECK(native());
        a.failFar=false;
        a.draw(d);covered(true);a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        // The model arena can convert before terrain arrives. Its actor
        // coverage is independent of whether the baked terrain term stays.
        d.terrain.reset();
        a.draw(d);covered(true);a.submit(d);CHECK(!gate.hideTerrain()&&gate.blob()==40);
        a.draw(d);covered(false);a.submit(d);CHECK(native());
        explicitTerrain=true;
        a.draw(d);covered(true);a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        explicitTerrain=false;
        d.regional.reset();d.terrain=at(terrain);
        a.draw(d);covered(true);a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        d.terrain.reset();
        a.draw(d);covered(true);a.submit(d);CHECK(native()); // cold far cache
        a.farRequested=false;
        a.draw(d);covered(true);a.submit(d);CHECK(gate.hideTerrain()&&gate.blob()==40);
        a.oneTime=false;a.draw(d);covered(true);a.submit(d);CHECK(native());
    }
    std::printf("Static sun publication failures=%u\n",failures);
    return failures?1:0;
}
