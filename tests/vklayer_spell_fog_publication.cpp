// Real early spell admission and publication. A fake device observes barriers,
// copies and folded binds without executing shaders or opening a client.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "spell_open_pass.inc"

namespace nlvk {
enum class DrawClass {Spell};
const char* drawClassName(DrawClass){return "spell";}
enum class Family {Fog};
struct CpuFamilyScope {explicit CpuFamilyScope(Family){}};
struct AoSettings {
    bool worldFog=true,live=true,masks=true,fogTerrain=true;
    bool fogParity=false,regionalFog=false,debug=false,weather=false,godrays=false,staticShadows=false,fogNoise=false;
    int rainFog=0;float depthMax=1;
};
struct HazeInputs {float projection=1,fog=1,rows[16]{};};
struct FrameState {
    bool camera=true,sky=true,outdoorFog=true,hazeInputs=true;
    char map[64]="Azeroth";float projection=1,fog=1,projectionRows[16]{};uint64_t serial=0;
};
void readWorld(FrameState&){}
bool skySourceMayCast(const FrameState&,const AoSettings&,unsigned){return false;}
}
#include "spell_fog_consumer_state.h"
using SpellState=SpellFogConsumerState;
namespace NorthlightWeather {float stormWeight(int,bool){return 0;}}
namespace NorthlightWeatherEffects {int derive(int,int,int){return 0;}}
namespace NorthlightForever {struct Frame {bool valid=true;};}
struct ReplayOp {enum Kind {State,Pipeline} kind;};
struct Journal {
    bool primaryJournal=true,primaryBroken=false,waterJournal=true,waterUnsupported=false;
    uint64_t earlySpellStamp=7;
    std::vector<ReplayOp> primaryState;
};
struct HostWorld {
    struct {uint32_t w=1,h=1;VkCommandBuffer owner{};} key;
    VkRect2D area{{0,0},{1,1}};bool sampledColor=true;VkFormat colorFormat=VK_FORMAT_B8G8R8A8_UNORM;
};
struct HostFrame {HostWorld world;VkBuffer regs=1;};
struct HostTexture {VkImageView view=0;bool linear=false;VkImageLayout layout{};VkSampler wrap{};};
struct HostPass {float (*rows)[4]{};size_t rowCount=0;HostTexture textures[16];};
struct HostTarget {VkImage image=9;VkImageView view=9;};
enum class Fault {None,Upload,Curve,Stamp};
uint64_t stamp=7;
bool missingStamp=false;
const auto primary=reinterpret_cast<VkCommandBuffer>(uintptr_t(8)),secondary=reinterpret_cast<VkCommandBuffer>(uintptr_t(16));
struct Device {
    SpellState spellConsumer;
    std::atomic<unsigned> spellFogEarlyRejected{};
    std::unordered_map<VkCommandBuffer,Journal*> replayLists;
    struct {int state(){return 0;}} climate;
    struct {struct {struct {
        bool usable=false,resident=false;VkEvent uploaded{};HostTarget image;VkSampler wrap{};
    } texture;} noise;} host;
    nlvk::FrameState frameState;
    bool staticSunFormat=false;
    VkDevice handle{};
    Fault fault=Fault::None;
    unsigned copies=0,binds=0,ends=0,resumes=0,curves=0;
    VkDeviceSize expectedOffset=0;
    bool canWrite=false,readable=false;
    VkResult GetEventStatus(VkDevice,VkEvent){return VK_EVENT_RESET;}
    void CmdBindPipeline(VkCommandBuffer,VkPipelineBindPoint,VkPipeline){++binds;}
    void CmdBindDescriptorSets(VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout,uint32_t,uint32_t,
                               const VkDescriptorSet*,uint32_t,const uint32_t* offset){
        assert(*offset==0&&readable);
    }
    void CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags src,VkPipelineStageFlags dst,VkDependencyFlags,
                            uint32_t n,const VkMemoryBarrier* memory,uint32_t,const VkBufferMemoryBarrier*,
                            uint32_t,const VkImageMemoryBarrier*){
        if(dst&VK_PIPELINE_STAGE_TRANSFER_BIT){
            // Rewriting the primary's slot must wait for the preceding pass's fragment reads.
            assert(src&VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            canWrite=true;
        }else{
            assert((src&VK_PIPELINE_STAGE_TRANSFER_BIT)&&(dst&VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT));
            assert(n&&(memory->srcAccessMask&VK_ACCESS_TRANSFER_WRITE_BIT)&&(memory->dstAccessMask&VK_ACCESS_SHADER_READ_BIT));
            readable=true;
        }
    }
    void CmdCopyImageToBuffer(VkCommandBuffer,VkImage,VkImageLayout,VkBuffer,uint32_t count,const VkBufferImageCopy* copy){
        assert(canWrite&&count==1&&copy->bufferOffset==expectedOffset);
        canWrite=readable=false;++copies;
    }
    void CmdEndRenderPass(VkCommandBuffer){++ends;}
    void CmdBeginRenderPass(VkCommandBuffer,const VkRenderPassBeginInfo* begin,VkSubpassContents contents){
        assert(begin->renderPass==3&&begin->framebuffer==2&&contents==VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
        ++resumes;
    }
};
std::mutex replayLock,objectLock,aoLock,frameLock,hostLock;
nlvk::AoSettings aoSettings;
constexpr bool replayEnabled=true;
struct RestoreState {Device* dev;VkCommandBuffer cb;std::vector<ReplayOp> ops;};
struct EffectCpuScope {explicit EffectCpuScope(Device*){}};
void logf(const char*,...){}
uint64_t hid(uint64_t h){return h;}
uint64_t worldFrame(){return stamp;}
uint64_t spellFogOpenFrame(bool){
    if(missingStamp){missingStamp=false;return 0;}
    return stamp;
}
bool spellConsumerTrace(){return false;}
bool spellTraceWindow(SpellState&){return false;}
bool spellFogConsumerEnabled(){return true;}
bool spellFogEarlyWanted(){return true;}
int spellFogCurveMode(){return 0;}
void restoreEffectBind(Device*,VkCommandBuffer,VkPipeline){}
bool hostWorld(Device*,const OpenPass&,HostWorld&){return true;}
void requireDryFogCamera(nlvk::FrameState&){}
void readHazeInputs(Device*,const OpenPass&,nlvk::FrameState&){}
void useHazeInputs(nlvk::FrameState&,const nlvk::HazeInputs&){}
NorthlightForever::Frame atmosphereProfile(Device*,const nlvk::FrameState&,float,bool){return {};}
bool fogVolumeBank(const NorthlightForever::Frame&,const nlvk::FrameState&,float (*)[4]){return true;}
const int* fogTerrain(Device*,const nlvk::FrameState&,bool){static int terrain;return &terrain;}
float fogVolumeNoiseWeight(float (*)[4]){return 0;}
HostFrame* hostFrame(Device*,const HostWorld&){static HostFrame f;return &f;}
void hostBeginFrame(Device*,VkCommandBuffer){}
VkImageView uploadFogTerrain(Device* dev,VkCommandBuffer,HostFrame&,const int*){return dev->fault==Fault::Upload?0:4;}
HostTexture hostAtmosphereNoise(Device*,VkCommandBuffer){return {};}
void regionalFogRows(...){}
void fogVolumeCamera(...){}
void fogVolumeTerrain(...){}
float fogVolumeNoiseSeconds(){return 0;}
const HostTarget* recordSpellFogCurve(Device* dev,VkCommandBuffer,HostFrame&,HostPass,bool,bool,const nlvk::FrameState&,bool,bool){
    static HostTarget curve;
    ++dev->curves;
    if(dev->fault==Fault::Stamp)missingStamp=true;
    return dev->fault==Fault::Curve?nullptr:&curve;
}
bool canSplitWorld(Device*,const OpenPass&){return true;}
Journal* waterSecondary(Device* d,const OpenPass&,VkCommandBuffer cb){return d->replayLists.at(cb);}
VkRenderPass waterResumePass(Device*,VkRenderPass){return 3;}
#include "spell_publication.inc"

int main(){
    Device d;
    auto& s=d.spellConsumer;
    std::array<unsigned char,SpellState::SlotBytes*2> storage{};
    s.alignment=SpellState::SlotBytes;s.neutral=storage.data();s.usable=true;
    s.variants[4]={5,6,3,1,nlvk::DrawClass::Spell};
    Journal journal;
    d.replayLists[primary]=d.replayLists[secondary]=&journal;
    auto& owner=s.recordings[primary];
    owner.once=true;owner.bound=4;
    OpenPass pass{1,2};pass.earlySpellStamp=stamp;
    auto draw=[&]{return spellConsumerDraw(&d,primary,"draw",1);};
    assert(inlineEarlySpellFog(&d,primary,pass)&&draw()==4);
    spellConsumerInlineEnd(&d,primary);
    assert(d.copies==1&&d.binds==1&&!draw());
    unsigned stale=0;
    for(auto fault:{Fault::Curve,Fault::Upload,Fault::Stamp}){
        d.fault=fault;
        const auto active=inlineEarlySpellFog(&d,primary,pass);
        const auto folded=draw();
        if(active||folded||owner.frame)++stale;
        spellConsumerInlineEnd(&d,primary);
    }
    std::printf("Inline failures retaining a previous spell curve: %u\n",stale);
    if(stale)return 1;
    d.fault=Fault::None;
    assert(inlineEarlySpellFog(&d,primary,pass)&&draw()==4);
    assert(d.copies==2&&d.binds==2&&s.slots==1);
    owner.extendedSets=true;
    assert(!draw()&&d.binds==2);
    spellConsumerInlineEnd(&d,primary);
    assert(!d.ends&&!d.resumes);

    // A failed curve after splitting still has to resume the secondary pass exactly once.
    auto& worker=s.recordings[secondary];
    worker.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY;worker.once=true;
    worker.pass=pass.rp;worker.framebuffer=pass.fb;worker.frame=stamp;
    assert(spellConsumerLease(s,worker));
    pass.secondaries={secondary};pass.executes=1;pass.legacySecondary=true;
    d.fault=Fault::Curve;
    assert(splitEarlySpellFog(&d,primary,pass,1)&&d.ends==1&&d.resumes==1&&d.copies==2);
    worker.framebuffer=77;
    assert(!splitEarlySpellFog(&d,primary,pass,1)&&d.ends==1);
    worker.framebuffer=pass.fb;
    journal.earlySpellStamp=stamp-1;
    assert(!splitEarlySpellFog(&d,primary,pass,1)&&d.ends==1);
    journal.earlySpellStamp=stamp;
    d.expectedOffset=s.alignment*worker.slot;
    d.fault=Fault::None;
    assert(splitEarlySpellFog(&d,primary,pass,1)&&d.ends==2&&d.resumes==2&&d.copies==3);

    Device unavailable;
    auto& empty=unavailable.spellConsumer;
    empty.recordings[primary].once=true;
    assert(!spellConsumerInlineBegin(&unavailable,primary,pass)&&empty.slots==0);
    empty.usable=true;empty.slots=SpellState::Capacity;empty.neutral=storage.data();
    assert(!spellConsumerInlineBegin(&unavailable,primary,pass)&&empty.slots==SpellState::Capacity);
}
