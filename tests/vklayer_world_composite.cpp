// Production composite, with no Vulkan loader or hardware. Only the neutral
// texel and shader modules are substitutes for the lighting inputs.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
#include "receiver_light_bank.h"
#include "composite_distance.h"
#include "world_composite_state.inc"

namespace nlvk {
enum class Family { Other,Hdr };
namespace worldlighting::composite {
enum { Depth,Scene,WaterMask,WaterDiffuse,WaterBounce,EffectCoverage,CurrentDistance,
       LightingBuffer,BaselineLighting,PrelitDaylight,AmbientOcclusion,CurrentLocalLighting,HdrLinearBase };
}
struct Fog {};
void legacyFogRows(const Fog&,float*,float*){}
struct Shader {const uint32_t* code;size_t bytes=4;};
constexpr uint32_t Main=1,Room=2,Unlit=3;
Shader worldComposite(){return {&Main};}
Shader worldCompositeHdr(){return {&Main};}
Shader worldWaterComposite(){return {&Main};}
Shader worldWaterCompositeHdr(){return {&Main};}
Shader worldCompositeDistance(){return {&Main};}
Shader worldPrelitComposite(){return {&Room};}
Shader worldPrelitCompositeHdr(){return {&Room};}
Shader worldWaterPrelitComposite(){return {&Room};}
Shader worldWaterPrelitCompositeHdr(){return {&Room};}
Shader worldPrelitCompositeDistance(){return {&Room};}
Shader worldUnlitComposite(){return {&Unlit};}
Shader worldUnlitCompositeHdr(){return {&Unlit};}
}
constexpr uint32_t effect_copy_frag_spv[]={4};
struct Record {
    unsigned code;
    HostPass::Stencil stencil;
    std::array<float,4> row{};
};
struct Device {
    struct {std::atomic<bool> passLogged{false};} marks;
    unsigned fail=0,prepared=0;
    const char* stage=nullptr;
    std::vector<Record> writes;
};
std::mutex hostLock;
void logf(const char*,...){}
bool hostFloatScene(const HostFrame&){return false;}
const HostTarget* worldLightingTexel(Device*,VkCommandBuffer,HostFrame&,const char*,const float (&)[4]){
    static HostTarget neutral{0,0,3,1,1};
    return &neutral;
}

struct HostStage {
    Device* dev;
    HostStage(Device* d,VkCommandBuffer,const char* name,nlvk::Family family):dev(d){
        assert(!d->stage);
        assert((family==nlvk::Family::Hdr)==!std::strcmp(name,"hdr receiver base"));
        d->stage=name;
    }
    ~HostStage(){dev->stage=nullptr;}
};
bool hostPrepareDraw(Device* dev,HostFrame&,const HostPass& p,HostDrawState& draw){
    ++dev->prepared;
    if(dev->fail==*p.code)return false;
    draw.pipeline=*p.code;
    draw.framebuffer=p.target?p.target->view:1;
    return true;
}
void hostRecordDraw(Device* dev,VkCommandBuffer,const HostFrame&,const HostPass& p,const HostDrawState& draw){
    assert(dev->stage&&!std::strcmp(dev->stage,p.name));
    assert(draw.pipeline==*p.code&&draw.framebuffer==(p.target?p.target->view:1));
    Record write{*p.code,p.stencil};
    if(*p.code==4){
        assert(p.target&&p.textures[0].view==7&&!p.stencil.on);
    }else{
        assert(p.blend.colorWriteMask==(p.target?0xfu:7u));
        if(p.target&&p.stencil.on)assert(p.loadTarget);
        assert(p.rows&&p.rowCount==166);
        std::copy_n(p.rows[81],4,write.row.begin());
    }
    dev->writes.push_back(write);
}
bool hostDraw(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostPass& p,nlvk::Family family){
    HostDrawState draw;
    {std::lock_guard<std::mutex> guard(hostLock);if(!hostPrepareDraw(dev,f,p,draw))return false;}
    HostStage stage(dev,cb,p.name,family);
    hostRecordDraw(dev,cb,f,p,draw);
    return true;
}
#include "world_composite.inl"

namespace R=NorthlightUnlitReceiver;
enum Mode { Sdr,HdrSeeded,HdrFused };
constexpr unsigned Rooms=(1u<<1)|(1u<<R::RoomSharedTint);
bool check(Mode mode,unsigned levels,unsigned fail=0,bool stencil=true){
    Device dev;dev.fail=fail;
    HostFrame frame;
    if(!stencil)frame.depthStencil=0;
    HostTarget image{0,0,6,64,32},base{0,0,7,64,32},target{0,0,8,64,32};
    WorldLightingFrame lighting;
    lighting.light=lighting.distance=lighting.baseline=lighting.prelit=lighting.zero=&image;
    lighting.roomLightRetention=43;
    const bool ok=drawWorldComposite(&dev,VK_NULL_HANDLE,frame,lighting,image,{levels,true},{},nullptr,
                                     mode==HdrSeeded?&base:nullptr,mode==Sdr?nullptr:&target);
    assert(!dev.stage);
    if(fail){
        std::printf("World composite mode=%d refused=%u success=%d writes=%zu\n",int(mode),fail,ok,dev.writes.size());
        return !ok&&dev.writes.empty();
    }
    assert(ok);
    const bool marked=stencil&&levels;
    const bool seed=mode==HdrSeeded&&marked;
    const bool unlit=marked&&(levels&ReceiverUnlit);
    const unsigned rooms=marked?(levels&Rooms):0;
    const auto mask=R::roomStencilMask(rooms,unlit);
    size_t i=0;
    if(seed)assert(dev.writes.at(i++).code==4);
    const std::array<float,4> zero{};
    const auto& main=dev.writes.at(i++);
    assert(main.code==nlvk::Main&&main.stencil.on==marked&&main.row==zero);
    if(marked)assert(main.stencil.reference==0&&main.stencil.compareMask==0x70);
    if(unlit){
        const auto& pass=dev.writes.at(i++);
        assert(pass.code==nlvk::Unlit&&pass.stencil.compareMask==mask&&pass.stencil.reference==R::Bit&&pass.row==zero);
    }
    for(unsigned level=0;level<R::RoomLevelCount;++level)if(rooms&(1u<<level)){
        const auto& pass=dev.writes.at(i++);
        assert(pass.code==nlvk::Room&&pass.stencil.compareMask==mask&&pass.stencil.reference==R::RoomRef[level]);
        float row[4];R::roomComposite(level,true,row,lighting.roomLightRetention);
        assert(std::equal(pass.row.begin(),pass.row.end(),row));
    }
    assert(i==dev.writes.size());
    return dev.prepared==1u+seed+unlit+bool(rooms);
}
int main(){
    bool ok=check(HdrSeeded,Rooms,4);
    for(auto mode:{Sdr,HdrSeeded,HdrFused}){
        for(auto fail:{nlvk::Main,nlvk::Unlit,nlvk::Room})ok&=check(mode,Rooms|ReceiverUnlit,fail);
        for(unsigned levels:{0u,ReceiverUnlit,Rooms,Rooms|ReceiverUnlit})ok&=check(mode,levels);
        ok&=check(mode,Rooms|ReceiverUnlit,0,false);
    }
    return ok?0:1;
}
