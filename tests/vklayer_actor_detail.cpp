// Real caster admission and split masks over a fixed set of decoded records.
#include "actor_selection.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <deque>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace nlvk {
namespace actor_shadow {struct Variant {};}
enum class Family {Shadows};
struct FrameState {float position[3]{},inverseView[16]{};bool hazeInputs=true;const char* map="test";};
struct AoSettings {struct {unsigned actorRadius=0,actorBudgetMiB=0,actorCpuMs=0,minSkinnedTriangles=0;} shadow;};
}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
void logf(const char*,...){}
std::atomic<unsigned> presents{};
std::mutex hostLock,objectLock;
using VkPipeline=void*;
using VkPipelineLayout=void*;
using VkCommandBuffer=void*;
struct VkDrawIndexedIndirectCommand {uint32_t indexCount,instanceCount,firstIndex;int32_t vertexOffset;uint32_t firstInstance;};
#include "actor_detail_state.inc"
struct Device {
    struct {
        ActorSelectionDevice selection;
        std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant> variants;
    } actorSun;
    void CmdDrawIndexed(VkCommandBuffer,uint32_t,uint32_t,uint32_t,int32_t,uint32_t){}
};
struct ReplayOp {
    enum {Actor} kind=Actor;
    struct {uint32_t set=0,instance=0;} actor;
    struct Indirect {bool args=false,indexed=false,count=false;} indirect;
    unsigned instances=1,primitives=100;
    VkPipeline pipeline{};
    std::function<void(Device*,VkCommandBuffer)> run;
    float x=0;
};
struct OpenPass {std::vector<ReplayOp> ops;};
#include "actor_detail_types.inc"

struct CulledDraw {uint32_t indices=3,instances=1,firstIndex=0;int32_t vertexOffset=0;uint32_t firstInstance=0;};
struct CulledDraws {const ReplayOp::Indirect* call;bool searched=false;std::vector<CulledDraw> draws;};
bool culledOnGpu(Device*,const ReplayOp::Indirect&){return true;}
void readCulledDraws(Device*,std::vector<CulledDraws>& items,size_t i){items[i].draws.resize(2);items[i].searched=true;}
template<class Emit>
void visitActorCommands(Device*,const OpenPass& world,const nlvk::FrameState&,
        const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>&,Emit emit,ActorFunnel&){
    for(const auto& op:world.ops)emit(ActorCommand{&op},op.pipeline,false);
}
ActorRecord readActorRecord(Device*,const ReplayOp& op,const nlvk::FrameState&){
    return {true,true,op.actor.instance,{op.actor.instance},{op.x,0,.5f}};
}
bool readIndirect(Device*,const ReplayOp& op,const nlvk::FrameState&,IndirectRead& out){
    // The second sub-draw includes an outlying instance, so it must stay whole on the near map.
    const auto bone=op.actor.instance;
    if(!bone)return true; // indirect count buffer is zero
    if(bone==UINT32_MAX)return false; // no host-visible count
    out.subs={{bone,1,0},{bone+1,2,3}};
    out.roots={0,0,.5f, 0,0,.5f, 2,0,.5f};
    return true;
}
bool readCulledIndirect(Device* dev,const ReplayOp& op,const std::vector<CulledDraw>&,const nlvk::FrameState& state,IndirectRead& out){
    return readIndirect(dev,op,state,out);
}
#include "actor_detail_select.inc"

namespace maps {
using VkRenderPass=unsigned;
using VkFramebuffer=unsigned;
using VkImageView=unsigned;
constexpr auto VK_NULL_HANDLE=0u,VK_SUCCESS=0u,VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO=1u;
constexpr auto VK_FORMAT_D32_SFLOAT=2u,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT=4u,VK_IMAGE_USAGE_SAMPLED_BIT=8u;
constexpr auto VK_IMAGE_ASPECT_DEPTH_BIT=2u,SunMapSize=1024u;
struct VkFramebufferCreateInfo {
    unsigned sType,renderPass=0,attachmentCount=0,width=0,height=0,layers=0;
    const VkImageView* pAttachments=nullptr;
};
struct HostTarget {VkImageView view=0;};
struct HostFrame {
    bool regs=true;
    struct Fb {VkRenderPass pass;std::vector<VkImageView> views;VkFramebuffer fb;};
    std::vector<Fb> framebuffers;
    std::list<std::pair<const char*,HostTarget>> targets;
};
struct Device {
    struct {
        bool enabled=true;unsigned pass=1,variants=1;
        std::atomic<bool> drawn{},indirectDrawn{};
    } actorSun;
    unsigned handle=1,images=0,freed=0,creates=0,recorded=0;
    bool failImage=false,failFramebuffer=false;
    unsigned CreateFramebuffer(unsigned,const VkFramebufferCreateInfo* info,void*,VkFramebuffer* out){
        assert(info->attachmentCount==1&&*info->pAttachments);
        ++creates;
        if(failFramebuffer)return 1;
        *out=creates;return VK_SUCCESS;
    }
};
bool hostImage(Device* dev,unsigned,unsigned,unsigned,HostTarget& target,unsigned,unsigned,unsigned){
    target.view=++dev->images;return !dev->failImage;
}
void hostFreeImage(Device* dev,HostTarget& target){++dev->freed;target={};}
bool actorReplaySet(Device*,HostFrame&){return true;}
template<class... Args> ActorProjectionDraws replayActorProjection(Device* dev,Args&&...){
    ++dev->recorded;
    return {1,0};
}
#include "actor_detail_targets.inc"

bool retry(bool image){
    Device dev;HostFrame frame;
    const float matrix[4][4]={};
    OpenPass world;world.ops.resize(1);
    ActorSelection selection;
    selection.commands.push_back({&world.ops[0]});
    selection.commands[0].region=ActorRegion::Detail;
    const auto draw=[&]{
        ActorProjectionDraws draws;
        return drawActorMap(&dev,nullptr,frame,world,{},"actor detail map",matrix,selection,SplitPass::Detail,draws);
    };
    dev.failImage=image;dev.failFramebuffer=!image;
    assert(!draw()&&!dev.recorded);
    dev.failImage=dev.failFramebuffer=false;
    const auto* recovered=draw();
    const auto* cached=draw();
    std::fprintf(stderr,"Actor %s failure recovered %d, images %u freed %u framebuffers %u recorded %u\n",
                 image?"image":"framebuffer",recovered!=nullptr,dev.images,dev.freed,dev.creates,dev.recorded);
    return recovered&&cached==recovered&&frame.targets.size()==1&&frame.framebuffers.size()==1&&
           dev.images==(image?2u:1u)&&dev.freed==unsigned(image)&&dev.creates==(image?1u:2u)&&dev.recorded==2;
}
}

namespace fakeClock {
struct LARGE_INTEGER {int64_t QuadPart=0;};
int64_t nowUs=0;
unsigned clockReads=0;
void QueryPerformanceCounter(LARGE_INTEGER* counter){++clockReads;counter->QuadPart=nowUs;}
void QueryPerformanceFrequency(LARGE_INTEGER* frequency){++clockReads;frequency->QuadPart=1000000;}
#include "actor_cpu_timer.inc"

// Each synthetic frame has the same duration, independently of the mix of actor work and fog.
void frame(Device* dev,unsigned budget,int sunUs,int lampUs,int fogUs){
    nowUs+=100000-sunUs*2-lampUs-fogUs;
    ActorCpuTimer cpuTimer(dev,budget);
    if(sunUs)for(unsigned source=0;source<2;++source){
#include "actor_cpu_sun.inc"
        nowUs+=sunUs;
    }
    if(lampUs){
#include "actor_cpu_lamp.inc"
        nowUs+=lampUs;
    }
    nowUs+=fogUs;
}

bool actorBudget(){
    namespace A=nlvk::actor_selection;
    A::Config config;config.radius=40;config.cpuMs=3;
    A::Candidate self;self.group=1;self.key=1;self.triangles=2000;self.hasRoot=true;self.root[0]=6;
    auto other=self;other.group=2;other.key=2;other.root[0]=36;other.root[1]=5;
    const std::vector<A::Candidate> crowd{self,other};
    const float eye[3]={},pivot[3]={12,0,0};
    Device plain,fog,heavy,idle;
    for(unsigned i=0;i<40;++i)frame(&plain,3,200,200,0);
    for(unsigned i=0;i<40;++i)frame(&fog,3,200,200,12000);
    // Each span alone is below the budget. Together, they exceed it.
    for(unsigned i=0;i<40;++i)frame(&heavy,3,1500,1500,0);
    const auto idleStart=clockReads;
    for(unsigned i=0;i<40;++i)frame(&idle,3,0,0,12000);
    const auto idleEnd=clockReads;
    const auto report=[&](Device& dev){
        auto& state=dev.actorSun.selection;
        // Establish the self on the pivot ray and let the existing admission hysteresis settle.
        A::Report r;
        for(unsigned i=0;i<60;++i)r=state.selector.select(crowd,state.keep,config,eye,pivot);
        assert(state.keep[0]);
        return r;
    };
    const auto a=report(plain),b=report(fog),c=report(heavy),d=report(idle);
    const auto before=clockReads;
    frame(&heavy,0,1500,1500,12000);
    const auto reset=report(heavy);
    std::fprintf(stderr,"Actor radius/kept plain %u/%zu fog %u/%zu heavy %u/%zu idle %u/%zu reset %u/%zu\n",
                 a.radius,a.selected,b.radius,b.selected,c.radius,c.selected,d.radius,d.selected,reset.radius,reset.selected);
    return a.radius==40&&a.selected==2&&b.radius==40&&b.selected==2&&c.radius==12&&c.selected==1&&
           d.radius==40&&d.selected==2&&idleStart==idleEnd&&before==clockReads&&reset.radius==40&&reset.selected==2;
}
}

ActorSelection select(Device* dev,const OpenPass& world,unsigned source,const float* mapMatrix,unsigned budget=0){
    assert(source<2);
    nlvk::FrameState state;
    nlvk::AoSettings settings;
    settings.shadow.actorBudgetMiB=budget;
    struct {bool rawPivotValid=false;float rawPivot[3]{};} sunState;
    const bool detail=mapMatrix!=nullptr;
#include "actor_detail_call.inc"
    assert(selection.complete);
    return selection;
}

unsigned mask(const ActorSelection& plan){
    assert(plan.commands.size()==5);
    const auto& c=plan.commands;
    assert(c[0].region==c[1].region&&c[4].region==ActorRegion::Near);
    if(c[2].split)assert(plan.split.size()==1&&plan.split[0]==std::vector<char>({1,0}));
    const unsigned bits=unsigned(c[0].region==ActorRegion::Detail) | (c[2].split?2u:0u) | (c[3].region==ActorRegion::Detail?4u:0u);
    assert(plan.hasDetail==(bits!=0));
    return bits;
}

bool coversActors([[maybe_unused]] const ActorSelection& selection){
    // Recording an indirect op returns a map even if the device will draw nothing.
    struct {bool nearActors=true,detailMap=false,actorCoverage=false;} output;
    const bool nearRecorded=true;
#include "actor_detail_coverage.inc"
    return output.actorCoverage;
}

int main(){
    namespace A=nlvk::actor_selection;
    constexpr float edge=NorthlightActorShadowMap::Inset-A::DetailRootMargin/NorthlightActorShadowMap::Radius;
    const float enter[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, edge-.001f,0,0,1};
    const float stay[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, edge+.001f,0,0,1};
    OpenPass world;world.ops.resize(4);
    world.ops[0].actor.instance=world.ops[1].actor.instance=12;
    world.ops[2].actor.instance=20;world.ops[2].instances=0;world.ops[2].indirect.args=true;
    world.ops[3].actor.instance=30;world.ops[3].instances=0;world.ops[3].indirect={true,true,true};
    Device forward,reverse,quota;
    {
        Device tested;
        OpenPass batch;
        batch.ops={world.ops[2]};
        batch.ops[0].indirect.count=true;
        batch.ops[0].actor.instance=0;
        const auto empty=select(&tested,batch,0,enter);
        assert(empty.commands.size()==1&&!coversActors(empty));
        batch.ops[0].actor.instance=UINT32_MAX;
        const auto unknown=select(&tested,batch,0,enter);
        assert(unknown.commands.size()==1&&!coversActors(unknown));
        batch.ops[0].actor.instance=20;
        assert(coversActors(select(&tested,batch,0,enter)));
        batch.ops[0].actor.instance=0;
        batch.ops.push_back(world.ops[0]);
        assert(coversActors(select(&tested,batch,0,enter)));
    }
    const auto sun=mask(select(&forward,world,0,enter));
    const auto moon=mask(select(&forward,world,1,stay));
    const auto moonFirst=mask(select(&reverse,world,1,stay));
    const auto sunLast=mask(select(&reverse,world,0,enter));
    select(&forward,world,1,nullptr);
    const auto retained=mask(select(&forward,world,0,stay));
    select(&forward,world,0,nullptr);
    const auto cleared=mask(select(&forward,world,0,stay));

    // Reset even when detail is off and the remaining commands have no direct candidates.
    OpenPass indirectOnly;
    indirectOnly.ops={world.ops[2],world.ops[3]};
    assert(mask(select(&reverse,world,1,enter))==7);
    select(&reverse,indirectOnly,1,nullptr);
    assert(mask(select(&reverse,world,1,stay))==0);
    assert(mask(select(&reverse,world,0,stay))==7);

    // The device allocation can be reused before the next present.
    std::optional<Device> device(std::in_place);
    assert(mask(select(&*device,world,0,enter))==7);
    device.emplace();
    assert(mask(select(&*device,world,0,stay))==0);

    // The first source ran out of budget and temporarily defers its second actor.
    // The cold second source can afford the same actor on its first appearance.
    world.ops.resize(2);
    world.ops[0].primitives=world.ops[1].primitives=10000;
    world.ops[0].x=10;world.ops[1].x=20;world.ops[1].actor.instance=13;
    const auto warm=select(&quota,world,0,nullptr,1);
    assert(warm.commands[0].region==ActorRegion::Near&&warm.commands[1].region==ActorRegion::Dropped);
    world.ops.erase(world.ops.begin());
    const bool delayed=select(&quota,world,0,nullptr,1).commands[0].region==ActorRegion::Dropped;
    const bool cold=select(&quota,world,1,nullptr,1).commands[0].region==ActorRegion::Near;
    std::fprintf(stderr,"Detail sun/moon %u/%u reversed %u/%u retained %u cleared %u, quota delayed %d cold %d\n",
                 sun,moon,sunLast,moonFirst,retained,cleared,delayed,cold);
    const bool image=maps::retry(true),framebuffer=maps::retry(false);
    return sun==7&&sunLast==sun&&!moon&&!moonFirst&&retained==7&&!cleared&&delayed&&cold&&fakeClock::actorBudget()&&image&&framebuffer?0:1;
}
