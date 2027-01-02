// Real temporal passes. Images start poisoned until a draw in this recording
// or an earlier successful submission has defined their contents.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "region_retry.h"
#include "screen_neutral.h"
#include "probe_gi_state.h"
#include "temporal_history.h"
#include "temporal_write_targets.h"
#include "replay_command.h"
#include "lamp_kept_faces.h"

struct RecordingState {
    struct {std::atomic<bool> used{false};} staticMirror;
    std::atomic<bool> magmaBakeTracked{false},magmaQueueSyncUsed{false};
    struct {VkCommandBuffer owner[2]{};} timer;
    struct {struct {VkCommandBuffer owner{};} slots[1];} hiddenWater;
    struct Capture {struct {VkCommandBuffer cb{};} recording;} tideglassSky;
    struct {struct Grid:Capture {std::vector<VkCommandBuffer> superseded;} grids[1];} tideglassRipples;
};
#include "temporal_state.inc"

namespace nlvk {
struct FrameWorldPasses {
    struct Merge {static constexpr unsigned MaxInlineCopies=3;};
    void reject(uintptr_t){}
    void finish(uintptr_t){}
    void forget(uintptr_t){}
};
struct WorldBoundary {bool atUI(size_t)const{return false;}};
struct FrameState {
    uint64_t serial=0;
    float position[3]{},view[16]{},inverseView[16]{},direct[3]{};
    char map[64]="A";
    struct {float px=1,py=1,nearZ=1,farZ=1000;} projection;
};
struct AoSettings {bool contactShadows=false,skyParity=false;int debug=0;float depthMax=1;};
struct SkyFrame {bool valid=false;float sourceWeights[2]{},sourceColors[2][3]{};bool sourceActive[2]{};};
enum class Family { Other,Fog };
namespace worldlighting {
namespace distance {enum {Depth};}
namespace removalSmooth {enum {BaselineLighting=1,Scene,AmbientOcclusion,NormalBuffer,LightingBuffer,CurrentDistance};}
namespace temporalLight {enum {LightingBuffer=1,BaselineLighting,Scene,AmbientOcclusion,NormalBuffer,CurrentDistance,
                              SmoothedLighting,DepthHistory,LightHistory};}
namespace fogTemporal {enum {Depth,FogBuffer,FogHistory,DepthHistory};}
}
struct Shader {const uint32_t* code{};size_t bytes=0;};
Shader worldDistance(){return {};}
Shader removalSmooth(){return {};}
Shader temporalLight(){return {};}
Shader temporalLightOnly(){return {};}
Shader fogTemporal(){return {};}
Shader fogTemporalKeepAlpha(){return {};}
}
namespace NorthlightEffectRegisters {
struct Camera {uint32_t w,h;float px,py,nearZ,farZ,min,max;};
void cameraRows(Camera,const float*,float (*)[4]){}
}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
std::atomic<unsigned> presents{},gpuBudgetLevel{};
void logf(const char*,...){}
std::mutex hostLock;
uint64_t clockMs=100;
#define GetTickCount64 fixtureTickCount
uint64_t fixtureTickCount(){return clockMs;}
uint32_t effect_copy_frag_spv[1]{},world_normals_frag_spv[1]{};
struct HostKey {
    uint32_t w=64,h=48;
    VkCommandBuffer owner{};
    VkImageView color{},depth{};
    VkImage depthImage{};
};
struct HostFrame {
    struct {HostKey key;VkImage colorImage{};} world;
    HostHistoryImages* history=nullptr;
    uint64_t skippedHistoryFrame=0;
    VkFramebuffer sourceFramebuffer{};
    VkRenderPass sourcePass{};
    std::vector<unsigned> staticMirrorPins;
    bool replayableLampWrites=false;
    VkImageView depth=1;
    std::map<std::string,HostTarget> scratch;
};
struct HostPass {
    const char* name=nullptr;
    const uint32_t* code=nullptr;
    size_t bytes=0,rowCount=0;
    const float (*rows)[4]=nullptr;
    const HostTarget *target=nullptr,*more[2]{};
    bool clearTarget=false;
    struct {int colorWriteMask;} blend{};
    HostTexture textures[16]{};
};
HostTarget raw{0,0,2,32,24},zero{0,0,3,1,1},volume{0,0,4,32,24},actorNormals{0,0,5,64,48};
struct StaticSunFrame {const HostTarget *normals=nullptr,*modelNormals=nullptr;bool normalsDrawn=false;};
struct WorldLightingFrame {
    const HostTarget *raw=&::raw,*zero=&::zero,*baseline=&::raw,*normals=&::raw,*bottom=nullptr;
    const HostTarget *light=nullptr,*distance=nullptr,*ambient=nullptr;
    bool shadowed=false;
    float rows[166][4]{};
    HostTexture receiverDepth(const HostFrame& f)const{return {bottom?bottom->view:f.depth};}
};
struct Record {
    std::set<VkImageView> writes;
    bool poisoned=false;
    unsigned distancePasses=0;
    unsigned injects=0,reprojections=0,builds=0,resolves=0;
    VkImageView atlas=0,readHistory=0,prefixInput=0;
    float lightWeight=0,fogWeight=0,previousView=0;
    VkImageView light=0,depth=0,fog=0;
    bool modelNormals=false;
    VkImageView normalDepth=0,normalModel=0;
};
struct ComputeDriver {
    VkPipelineCache northlightPipelineCache{};
    bool failLayout=false,failModule=false;
    VkResult pipelineFailure=VK_SUCCESS;
    unsigned layouts=0,destroyedLayouts=0,pipelines=0,modules=0;
    VkResult CreateDescriptorSetLayout(VkDevice,const VkDescriptorSetLayoutCreateInfo*,const VkAllocationCallbacks*,VkDescriptorSetLayout* out){
        *out=++layouts;return VK_SUCCESS;
    }
    VkResult CreatePipelineLayout(VkDevice,const VkPipelineLayoutCreateInfo*,const VkAllocationCallbacks*,VkPipelineLayout* out){
        if(failLayout)return VK_ERROR_OUT_OF_HOST_MEMORY;
        *out=17;return VK_SUCCESS;
    }
    void DestroyDescriptorSetLayout(VkDevice,VkDescriptorSetLayout layout,const VkAllocationCallbacks*){
        if(layout)++destroyedLayouts;
    }
    VkResult CreateShaderModule(VkDevice,const VkShaderModuleCreateInfo*,const VkAllocationCallbacks*,VkShaderModule* out){
        ++modules;
        if(failModule)return VK_ERROR_OUT_OF_HOST_MEMORY;
        *out=modules;return VK_SUCCESS;
    }
    VkResult CreateComputePipelines(VkDevice,VkPipelineCache,uint32_t count,const VkComputePipelineCreateInfo*,
                                    const VkAllocationCallbacks*,VkPipeline* out){
        assert(count==1);++pipelines;
        if(pipelineFailure!=VK_SUCCESS)return pipelineFailure;
        *out=pipelines;return VK_SUCCESS;
    }
};
struct ReplayList {
    bool oneTime=true,active=true,broken=false,primaryBroken=false,boundaryStateLost=false;
    VkRenderPass inheritedPass{};
    VkFramebuffer inheritedFramebuffer{};
    std::vector<int> ops{1,2},primaryState{3};
    ReplayList()=default;
    ReplayList(const ReplayList& other){
        if(failCopy)throw std::bad_alloc();
        *this=other;
    }
    ReplayList& operator=(const ReplayList&)=default;
    static inline bool failCopy=false;
};
struct DynamicDepthRegistry {
    struct Command {VkCommandPool pool;int unused;};
    std::mutex commandLock;
    std::map<VkCommandBuffer,Command> commands;
};
struct Device : ComputeDriver {
    struct {nlvk::ProbeGi::Atlas3 atlas;} probeGi;
    struct : HostState {std::vector<std::pair<HostKey,HostFrame>> frames;} host;
    std::map<VkCommandBuffer,VkCommandPool> waterCommandPools;
    std::unordered_map<VkCommandBuffer,std::unique_ptr<ReplayList>> replayLists;
    std::set<VkCommandBuffer> pendingWorld,openPasses;
    bool waterSceneDevice=false;
    struct {
        bool maskSupported=false;
        std::mutex pipelineLock;
        std::map<VkCommandBuffer,VkCommandPool> commandPools;
    } aurora;
    std::atomic<bool> waterReleaseLogged{false};
    nlvk::FrameWorldPasses frameWorld;
    DynamicDepthRegistry dynamicDepth;
    struct {struct Slot {VkCommandBuffer recordedCb{};} flashSlots[1],visReadback[1];} skyTextures;
    VkResult endResult=VK_SUCCESS,resetResult=VK_SUCCESS;
    VkResult EndCommandBuffer(VkCommandBuffer){return endResult;}
    VkResult ResetCommandBuffer(VkCommandBuffer,VkCommandBufferResetFlags){return resetResult;}
    VkResult ResetCommandPool(VkDevice,VkCommandPool,VkCommandPoolResetFlags){return resetResult;}
    VkResult BeginCommandBuffer(VkCommandBuffer,const VkCommandBufferBeginInfo*){return resetResult;}
    VkCommandBuffer recycled{};
    VkResult AllocateCommandBuffers(VkDevice,const VkCommandBufferAllocateInfo*,VkCommandBuffer*){return VK_SUCCESS;}
    void reuse(VkCommandPool newPool){
        // A newly allocated pool may itself have a recycled handle.
        waterCommandPools[recycled]=newPool;
        replayLists[recycled]=std::make_unique<ReplayList>();
        host.timer.owner[0]=recycled;
        host.temporal.begin(this,recycled,true);
    }
    void FreeCommandBuffers(VkDevice,VkCommandPool,uint32_t,const VkCommandBuffer*){if(recycled)reuse(99);}
    void DestroyCommandPool(VkDevice,VkCommandPool pool,const VkAllocationCallbacks*){if(recycled)reuse(pool);}
    VkDevice handle{};
    uint64_t nextView=100;
    std::set<VkImageView> executed;
    std::map<VkCommandBuffer,Record> records;
    bool failImage=false,failSemaphore=false;
    unsigned imageCalls=0,failImageAt=0;
    bool failPrefix=false,failResolve=false;
    unsigned allocations=0,released=0,queries=0;
    uint64_t completed=UINT64_MAX;
    bool failQuery=false;
    static VkResult VKAPI_CALL counter(VkDevice device,VkSemaphore semaphore,uint64_t* value){
        assert(semaphore==77);
        auto* d=reinterpret_cast<Device*>(device);
        ++d->queries;
        *value=d->completed;
        return d->failQuery?VK_ERROR_DEVICE_LOST:VK_SUCCESS;
    }
    unsigned waits=0;
    bool stuck=false;
    static VkResult VKAPI_CALL waitTimeline(VkDevice device,const VkSemaphoreWaitInfo* info,uint64_t timeout){
        auto* d=reinterpret_cast<Device*>(device);
        assert(info->semaphoreCount==1&&*info->pSemaphores==77&&timeout&&timeout!=UINT64_MAX);
        ++d->waits;
        if(d->stuck)return VK_TIMEOUT;
        d->completed=*info->pValues;
        return VK_SUCCESS;
    }
    PFN_vkWaitSemaphores WaitSemaphores=waitTimeline;
    PFN_vkWaitSemaphoresKHR WaitSemaphoresKHR=nullptr;
    PFN_vkGetSemaphoreCounterValue GetSemaphoreCounterValue=counter;
    PFN_vkGetSemaphoreCounterValueKHR GetSemaphoreCounterValueKHR=nullptr;
    VkResult CreateSemaphore(VkDevice,const VkSemaphoreCreateInfo* info,const VkAllocationCallbacks*,VkSemaphore* out){
        const auto* type=static_cast<const VkSemaphoreTypeCreateInfo*>(info->pNext);
        assert(type->semaphoreType==VK_SEMAPHORE_TYPE_TIMELINE&&type->initialValue==0);
        if(failSemaphore)return VK_ERROR_OUT_OF_HOST_MEMORY;
        ++allocations;
        *out=77;
        return VK_SUCCESS;
    }
};
ReplayList primary;
ReplayList* replayListOf(VkCommandBuffer){return &primary;}
bool hostImage(Device* dev,uint32_t w,uint32_t h,VkFormat format,HostTarget& t,VkImageUsageFlags=0){
    if(++dev->imageCalls==dev->failImageAt||dev->failImage)return false;
    t={0,0,++dev->nextView,w,h,format};
    return true;
}
void hostFreeImage(Device* dev,HostTarget& t){
    if(t.view){++dev->released;dev->executed.erase(t.view);}
    t={};
}
#include "temporal_banks.inc"
const HostTarget* hostTarget(Device* d,HostFrame& f,const char* name,uint32_t w,uint32_t h,VkFormat format,VkImageUsageFlags=0){
    auto& t=f.scratch[name];
    if(!t.view&&!hostImage(d,w,h,format,t))return nullptr;
    return &t;
}
const HostTarget* worldLightingTexel(Device*,VkCommandBuffer,HostFrame&,NorthlightScreenNeutral::Kind kind){
    assert(kind==NorthlightScreenNeutral::Ambient);
    return &zero;
}
const HostTarget* hostSceneCopy(Device*,VkCommandBuffer,HostFrame&,nlvk::Family,const char*,const char*){return &raw;}
bool hostDraw(Device* d,VkCommandBuffer cb,HostFrame&,const HostPass& pass,nlvk::Family){
    auto& r=d->records[cb];
    for(auto& texture:pass.textures){
        if(texture.view<100)continue;
        if(!d->executed.count(texture.view)&&!r.writes.count(texture.view))r.poisoned=true;
        assert(texture.view!=pass.target->view&&(!pass.more[0]||texture.view!=pass.more[0]->view));
    }
    if(!std::strcmp(pass.name,"atmosphere froxel resolve")){
        if(d->failResolve)return false;
        ++r.resolves;
        r.atlas=pass.textures[0].view;
    }else if(!std::strcmp(pass.name,"temporal light")){
        r.lightWeight=pass.rows[57][0];
        r.previousView=pass.rows[53][0];
        r.light=pass.target->view;
        if(pass.more[0]){++r.distancePasses;r.depth=pass.more[0]->view;}
    }else if(!std::strcmp(pass.name,"world normals")){
        r.modelNormals=pass.rows[79][0]>.5f;
        r.normalDepth=pass.textures[1].view;r.normalModel=pass.textures[13].view;
    }else if(!std::strcmp(pass.name,"fog temporal")){
        r.fogWeight=pass.rows[64][1];
        r.fog=pass.target->view;
    }else if(!std::strcmp(pass.name,"fog world distance")||!std::strcmp(pass.name,"world distance")){
        ++r.distancePasses;r.depth=pass.target->view;
    }
    r.writes.insert(pass.target->view);
    if(pass.more[0])r.writes.insert(pass.more[0]->view);
    return true;
}
#include "light_history.inl"
#include "fog_history.inl"
#include "lighting_normals.inc"

const auto a=reinterpret_cast<VkCommandBuffer>(uintptr_t(16)),b=reinterpret_cast<VkCommandBuffer>(uintptr_t(32));
const auto q1=reinterpret_cast<VkQueue>(uintptr_t(3)),q2=reinterpret_cast<VkQueue>(uintptr_t(4));
#include "vklayer_froxel_history_cases.inl"
std::mutex replayLock,passLock,objectLock;
std::atomic<unsigned> deviceEpoch{0};
bool markerEnabled=true,replayEnabled=true;
Device* currentDevice{};
template<class T> Device* deviceOf(T){return currentDevice;}
void terrainAutoAllocate(Device*,const VkCommandBufferAllocateInfo&,VkCommandBuffer*){}
void blobAllocateLocked(Device*,VkCommandPool,VkCommandBuffer){}
void blobResetLocked(Device*,VkCommandBuffer){}
void blobFreeLocked(Device*,uint32_t,const VkCommandBuffer*){}
void blobPoolLocked(Device*,VkCommandPool,bool){}
void spellConsumerAllocate(Device*,const VkCommandBufferAllocateInfo&,VkCommandBuffer*){}
void clearDynamicDepth(Device*,VkCommandBuffer){}
void resetDynamicDepthPool(Device*,VkCommandPool,bool){}
struct SplashBinding {VkCommandBuffer cb{};};
SplashBinding& splashBinding(VkCommandBuffer){static SplashBinding binding;return binding;}
void terrainAutoBegin(Device*,VkCommandBuffer,const VkCommandBufferBeginInfo&){}
void spellConsumerBegin(Device*,VkCommandBuffer,const VkCommandBufferBeginInfo&){}
void terrainAutoForgetCommands(Device*,VkCommandPool,uint32_t,const VkCommandBuffer*,bool){}
void spellConsumerForgetCommands(Device*,VkCommandPool,uint32_t,const VkCommandBuffer*,bool){}
void auroraMaskCommands(Device*,VkCommandPool,uint32_t,const VkCommandBuffer*,bool){}
void auroraRadianceForgetCommands(Device*,VkCommandPool,uint32_t,const VkCommandBuffer*){}
namespace stockhdr {void forget(Device*,VkCommandPool,uint32_t,const VkCommandBuffer*){}}
void hostResetMagmaBake(Device*,VkCommandBuffer){}
#define NL_RECORD(...) ((void)0)
void hostFreeFrame(Device* dev,HostFrame& f){hostReleaseHistoryBank(dev,f);}
#include "temporal_lifecycle.inc"

struct World {
    Device d;
    HostFrame fa,fb;
    nlvk::FrameState state;
    nlvk::AoSettings settings;
    World(){d.handle=reinterpret_cast<VkDevice>(&d);d.host.temporal.configure(1,1,false);d.host.compute.storageImages=true;}
    ~World(){
        hostReleaseHistoryBank(&d,fa);
        hostReleaseHistoryBank(&d,fb);
        hostPruneHistoryBanks(&d,0);
        assert(d.host.historyBanks.empty());
    }
    void resize(HostFrame& f){
        hostReleaseHistoryBank(&d,f);
        f={};
        f.world.key={raw.w*2,raw.h*2};
    }
    Record& draw(VkCommandBuffer cb,uint64_t serial,bool light=true,bool shadowed=false,bool wet=false){
        state.serial=serial;
        state.view[0]=float(serial);
        auto& f=cb==a?fa:fb;
        f.world.key.owner=cb;
        if(light){
            WorldLightingFrame lighting;
            lighting.shadowed=shadowed;
            if(wet)lighting.bottom=&volume;
            assert(drawLightHistory(&d,cb,f,state,settings,{},lighting)&&lighting.light&&lighting.distance&&lighting.ambient==&zero);
        }
        drawFogTemporal(&d,cb,f,FogHistoryKind::Regional,state,settings,volume,false);
        return d.records[cb];
    }
    void discard(VkCommandBuffer cb){
        hostForgetRecordings(&d,VK_NULL_HANDLE,1,&cb);
        d.records.erase(cb);
    }
    template<class Batch=VkSubmitInfo>
    void submit(VkCommandBuffer cb,VkQueue queue=q1,bool fail=false,uint32_t count=1){
        auto& t=d.host.temporal;
        const bool owner=t.owner.load()==cb;
        const bool signal=owner&&t.multipleQueues;
        const bool wait=signal&&t.lastQueue&&queue!=t.lastQueue&&!d.stuck;
        const auto before=t.lastUse;
        const auto prior=t.submitted.light.produced;
        std::vector<Batch> inputs(count);
        for(auto& batch:inputs)batch.pNext=this;
        unsigned calls=0;
        auto submitted=[&](uint32_t n,const Batch* all){
            ++calls;
            assert(n==count+unsigned(signal)+unsigned(wait));
            for(unsigned i=0;i<count;++i)assert(all[i+unsigned(wait)].pNext==this);
            if(signal){
                assert(d.allocations==1);
                const auto& last=all[n-1];
                if constexpr(std::is_same_v<Batch,VkSubmitInfo>){
                    const auto* after=static_cast<const VkTimelineSemaphoreSubmitInfo*>(last.pNext);
                    assert(last.signalSemaphoreCount==1&&*last.pSignalSemaphores==77&&*after->pSignalSemaphoreValues==before+1);
                    if(wait){
                        const auto* first=static_cast<const VkTimelineSemaphoreSubmitInfo*>(all[0].pNext);
                        assert(all[0].waitSemaphoreCount==1&&*all[0].pWaitSemaphores==77&&*first->pWaitSemaphoreValues==before);
                        assert(*all[0].pWaitDstStageMask==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
                    }
                }else{
                    assert(last.signalSemaphoreInfoCount==1&&last.pSignalSemaphoreInfos->semaphore==77);
                    assert(last.pSignalSemaphoreInfos->value==before+1);
                    if(wait){
                        assert(all[0].waitSemaphoreInfoCount==1&&all[0].pWaitSemaphoreInfos->semaphore==77);
                        assert(all[0].pWaitSemaphoreInfos->value==before);
                        assert(all[0].pWaitSemaphoreInfos->stageMask==VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
                    }
                }
            }
            assert(t.lastUse==before&&t.submitted.light.produced==prior);
            return fail?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
        };
        auto result=hostSubmitHistory(&d,queue,count,inputs.data(),[cb](auto c){return c==cb;},submitted);
        assert(calls==1&&result==(fail?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS));
        assert(t.lastUse==before+unsigned(owner&&!fail));
        if(!fail){
            auto& r=d.records[cb];
            d.executed.insert(r.writes.begin(),r.writes.end());
            d.records.erase(cb);
        }else assert(t.owner.load()==cb&&t.submitted.light.produced==prior);
    }
};

bool journalCases(){
    Device d;
    currentDevice=&d;
    auto allocate=[&](VkCommandBuffer cb,VkCommandPool pool,VkCommandBufferLevel level){
        VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        info.level=level;info.commandPool=pool;info.commandBufferCount=1;
        assert(AllocateCommandBuffers(d.handle,&info,&cb)==VK_SUCCESS);
        d.replayLists[cb]=std::make_unique<ReplayList>();
    };
    allocate(a,11,VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    allocate(b,22,VK_COMMAND_BUFFER_LEVEL_SECONDARY);
    d.openPasses.insert(a);d.pendingWorld.insert(a);
    d.resetResult=VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(ResetCommandPool(d.handle,11,0)==d.resetResult&&d.openPasses.count(a)&&d.pendingWorld.count(a));
    d.resetResult=VK_SUCCESS;
    assert(ResetCommandPool(d.handle,11,0)==VK_SUCCESS);
    const bool reset=!d.openPasses.count(a)&&!d.pendingWorld.count(a);
    ReplayList::failCopy=true;
    assert(!copyInlineJournal(&d,a,1,55,66));
    const bool atomic=!d.replayLists.count(inlineCopyKey(a,1));
    ReplayList::failCopy=false;
    for(unsigned i=1;i<=MaxInlineCopies;++i){
        const auto key=copyInlineJournal(&d,a,i,55,66);
        assert(key==inlineCopyKey(a,i)&&isInlineCopyKey(key));
        const auto& copy=*d.replayLists.at(key);
        assert(copy.inheritedPass==55&&copy.inheritedFramebuffer==66);
        assert(copy.primaryState.empty()&&copy.ops==d.replayLists.at(a)->ops);
    }
    assert(!copyInlineJournal(&d,a,MaxInlineCopies+1,55,66));
    d.openPasses.insert(a);
    FreeCommandBuffers(d.handle,11,1,&a);
    const bool freed=!d.openPasses.count(a)&&d.replayLists.size()==1&&d.replayLists.count(b);
    allocate(a,11,VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    assert(copyInlineJournal(&d,a,1,77,88));
    DestroyCommandPool(d.handle,22,nullptr);
    const bool secondary=!d.replayLists.count(b)&&d.replayLists.count(a)&&d.replayLists.count(inlineCopyKey(a,1));
    DestroyCommandPool(d.handle,11,nullptr);
    currentDevice=nullptr;
    std::fprintf(stderr,"Journal reset=%d failed copy isolated=%d free=%d secondary=%d remaining=%zu\n",
                 reset,atomic,freed,secondary,d.replayLists.size());
    return reset&&atomic&&freed&&secondary&&d.replayLists.empty();
}

void mirrorPinResets(){
    World w;
    auto& d=w.d;
    currentDevice=&d;
    d.host.staticMirror.used=true; // No magma tracking.
    d.waterCommandPools[a]=11;
    d.waterCommandPools[b]=22;
    auto& frames=d.host.frames;
    for(auto cb:{a,b,a}){
        auto& frame=frames.emplace_back();
        frame.first.owner=cb;
        frame.second.staticMirrorPins.push_back(1);
        frame.second.replayableLampWrites=true;
    }
    auto pins=[&](size_t x,size_t y){
        assert(frames[0].second.staticMirrorPins.size()==x&&frames[2].second.staticMirrorPins.size()==x);
        assert(frames[1].second.staticMirrorPins.size()==y);
        assert(frames[0].second.replayableLampWrites==bool(x)&&frames[2].second.replayableLampWrites==bool(x));
        assert(frames[1].second.replayableLampWrites==bool(y));
    };
    auto& atlas=d.probeGi.atlas;
    atlas.writer=a;
    atlas.retired.emplace().writer=b;
    d.resetResult=VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(ResetCommandBuffer(a,0)==d.resetResult);
    assert(ResetCommandPool(d.handle,22,0)==d.resetResult);
    assert(atlas.writer==a&&atlas.retired->writer==b);
    pins(1,1);
    d.resetResult=VK_SUCCESS;
    assert(ResetCommandPool(d.handle,33,0)==VK_SUCCESS);
    assert(atlas.writer==a&&atlas.retired->writer==b);
    pins(1,1);
    assert(ResetCommandBuffer(b,0)==VK_SUCCESS);
    assert(atlas.writer==a&&!atlas.retired->writer);
    pins(1,0);
    frames[1].second.staticMirrorPins.push_back(2);
    frames[1].second.replayableLampWrites=true;
    assert(ResetCommandPool(d.handle,11,0)==VK_SUCCESS);
    assert(!atlas.writer&&!atlas.retired->writer);
    pins(0,1);
    currentDevice=nullptr;
}

bool lifecycleCases(){
    World w;
    auto& d=w.d;
    currentDevice=&d;
    auto& t=d.host.temporal;
    w.draw(a,1);
    d.pendingWorld.insert(a);
    assert(EndCommandBuffer(a)==VK_SUCCESS&&t.owner.load()==a);
    assert(!d.pendingWorld.count(a)); // No UI draw arrived before the recording ended.
    w.submit(a);
    w.draw(b,2);
    d.host.timer.owner[0]=a;
    d.host.timer.owner[1]=b;
    d.endResult=VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(EndCommandBuffer(b)==d.endResult);
    const bool ended=!t.owner.load()&&t.submitted.light.produced==1&&
        d.host.timer.owner[0]==a&&!d.host.timer.owner[1];
    w.discard(b);
    w.draw(a,3);
    d.resetResult=VK_ERROR_DEVICE_LOST;
    assert(ResetCommandBuffer(a,0)==d.resetResult&&t.owner.load()==a);
    d.resetResult=VK_SUCCESS;
    assert(ResetCommandBuffer(a,0)==VK_SUCCESS&&!t.owner.load());
    w.draw(b,4);
    d.waterCommandPools[a]=11;
    d.waterCommandPools[b]=22;
    d.resetResult=VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(ResetCommandPool(d.handle,22,0)==d.resetResult&&t.owner.load()==b);
    d.resetResult=VK_SUCCESS;
    assert(ResetCommandPool(d.handle,11,0)==VK_SUCCESS&&t.owner.load()==b);
    assert(ResetCommandPool(d.handle,22,0)==VK_SUCCESS&&!t.owner.load());
    w.draw(a,5);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    assert(reRecord(&d,b,&begin)==VK_SUCCESS&&t.owner.load()==a);
    assert(reRecord(&d,a,&begin)==VK_SUCCESS&&!t.owner.load()&&t.submitted.light.produced==1);
    assert(w.fa.history==w.fb.history&&w.fa.history->frames==2&&!d.released);
    w.state.serial=6;
    const bool guarded=!drawFogTemporal(&d,b,w.fa,FogHistoryKind::Regional,w.state,w.settings,volume,false)&&
        !t.owner.load()&&!w.fa.skippedHistoryFrame;
    w.discard(b);
    auto recycled=[&](bool pool){
        d.waterCommandPools[a]=11;
        d.waterCommandPools[b]=22;
        d.replayLists[a]=std::make_unique<ReplayList>();
        d.host.timer.owner[0]=a;
        d.host.timer.owner[1]=b;
        d.recycled=a;
        if(pool)DestroyCommandPool(d.handle,11,nullptr);
        else FreeCommandBuffers(d.handle,11,1,&a);
        const bool kept=d.waterCommandPools[a]==(pool?11u:99u)&&d.replayLists.count(a)&&t.owner.load()==a&&
            d.host.timer.owner[0]==a&&d.host.timer.owner[1]==b;
        w.discard(a);
        return kept;
    };
    const bool freed=recycled(false),destroyed=recycled(true);
    currentDevice=nullptr;
    std::fprintf(stderr,"Failed end discarded=%d, frame isolated=%d, command reuse=%d, pool reuse=%d\n",
                 ended,guarded,freed,destroyed);
    return ended&&guarded&&freed&&destroyed;
}

template<class Batch> void lampSubmission(){
    World w;
    auto& history=w.d.host.temporal;
    nlvk::LampKeptFaces<2> faces;
    unsigned invalid=0;
    const auto begin=[&](uint64_t frame){
        w.draw(a,frame);
        assert(history.owner.load()==a);
        faces.begin(history.recording.lampRevision,[&](size_t slot){invalid|=1u<<slot;});
    };
    begin(1);
    faces.refresh(0);faces.drew(0,63);faces.forget(0,2);
    w.submit<Batch>(a,q1,true);
    assert(history.submitted.lampRevision==0);
    w.submit<Batch>(a); // A successful retry keeps the actor's face dirty.
    assert(history.submitted.lampRevision==1);
    begin(2);
    assert(!invalid&&faces.kept[0]==61);
    faces.refresh(0);faces.drew(0,2);
    w.submit<Batch>(a,q1,true);
    w.discard(a); // The next primary cannot sample an unsubmitted clear.
    begin(3);
    assert(invalid==1&&!faces.kept[0]);
    faces.refresh(0);faces.drew(0,63);
    w.submit<Batch>(a);
    invalid=0;
    begin(4);
    assert(!invalid&&faces.kept[0]==63);
    w.discard(a);
}

void submissionCases(){
    World w;
    auto& t=w.d.host.temporal;
    t.configure(1,2,true);
    w.d.failSemaphore=true;
    auto fallback=w.draw(b,1);
    assert(!t.owner.load()&&!fallback.poisoned&&fallback.light&&fallback.depth&&!fallback.fog);
    w.submit(b);
    w.d.failSemaphore=false;
    w.draw(a,2);
    w.d.host.timer.owner[0]=a;
    w.d.skyTextures.flashSlots[0].recordedCb=a;
    w.submit(a,q1,true);
    assert(w.d.host.timer.owner[0]==a&&w.d.skyTextures.flashSlots[0].recordedCb==a);
    auto early=w.draw(b,3);
    assert(!early.poisoned&&early.light&&!early.lightWeight&&!early.fog);
    w.submit<VkSubmitInfo2>(b,q2);
    w.submit(a);
    auto gap=w.draw(b,4);
    assert(!gap.poisoned&&!gap.lightWeight&&!gap.fogWeight);
    w.submit<VkSubmitInfo2>(b,q2,false,12);
    auto fresh=w.draw(a,5,true,true);
    assert(!fresh.poisoned&&fresh.lightWeight==.75f&&fresh.fogWeight==.85f&&fresh.distancePasses==1);
    w.submit(a,q1);
    w.draw(a,6);
    w.submit<VkSubmitInfo2>(a,q1,true);
    w.discard(a);
    assert(!t.owner.load()&&t.submitted.light.produced==3);
    for(unsigned mode=0;mode<3;++mode){
        t.configure(mode==1?2:1,mode==2?1:2,false);
        primary.oneTime=mode!=2;
        const auto local=w.draw(b,7+mode,true,true);
        assert(!t.owner.load()&&local.light&&local.depth&&!local.poisoned&&!local.lightWeight&&!local.fog);
        w.submit(b);
    }
    primary.oneTime=true;
}

void futureSignal(){
    // Queue 1 accepted a batch waiting for a future signal X. Queue 2
    // supplies X. It must not be made to wait on queue 1's completion.
    World w;
    auto& t=w.d.host.temporal;
    t.configure(1,2,true);
    w.d.completed=0;
    w.draw(a,1);
    w.submit(a,q1);
    const auto b2=w.draw(b,2);
    assert(!t.owner.load()&&b2.light&&b2.depth&&!b2.fog&&!b2.lightWeight&&w.d.queries==1);
    w.submit<VkSubmitInfo2>(b,q2);
    assert(t.lastUse==1&&t.lastQueue==q1);
    w.d.completed=1;
    w.d.failQuery=true;
    w.draw(a,3);
    assert(!t.owner.load());
    w.submit(a,q2);
    w.d.failQuery=false;
    w.d.GetSemaphoreCounterValue=nullptr;
    w.d.GetSemaphoreCounterValueKHR=Device::counter;
    const auto ready=w.draw(b,4);
    assert(t.owner.load()==b&&!ready.poisoned&&!ready.lightWeight&&w.d.queries);
    w.submit(b,q2);
    assert(t.lastUse==2);
}

// The client renders on one of its two queues and records the next frame while
// the GPU still draws the last one.
void framesInFlight(bool stuck){
    World w;
    auto& t=w.d.host.temporal;
    t.configure(1,2,true);
    uint64_t serial=0;
    VkCommandBuffer cb=a;
    const auto next=[&]()->Record&{cb=cb==a?b:a;return w.draw(cb,++serial);};
    for(unsigned i=0;i<nlvk::TemporalHistory::SettledSubmits;++i){
        next();
        assert(t.owner.load()==cb);
        w.submit(cb,q1);
        w.d.completed=t.lastUse;
    }
    for(unsigned i=0;i<6;++i){
        const auto frame=next();
        if(t.owner.load()!=cb||frame.lightWeight!=.75f||frame.fogWeight!=.85f){
            std::fprintf(stderr,"Frame %u in flight lost its history: light=%.2f fog=%.2f\n",i,frame.lightWeight,frame.fogWeight);
            std::exit(1);
        }
        assert(!frame.poisoned);
        w.submit(cb,q1);
        assert(w.d.completed<t.lastUse&&!w.d.waits);
    }
    // a queue change waits once, then pending frames are never trusted again
    next();
    assert(t.owner.load()==cb);
    w.d.stuck=stuck;
    w.submit(cb,q2);
    w.d.stuck=false;
    assert(w.d.waits==1&&t.lastQueue==q2);
    for(unsigned i=0;i<2*nlvk::TemporalHistory::SettledSubmits;++i){
        w.d.completed=t.lastUse;
        next();
        assert(t.owner.load()==cb);
        w.submit(cb,q2);
    }
    const auto unknown=next();
    assert(!t.owner.load()&&unknown.light&&!unknown.lightWeight&&!unknown.fog&&w.d.waits==1);
    w.submit(cb,q2);
}

void deferredTargets(){
    World w;
    const auto first=w.draw(a,1,false);
    auto& bank=*w.fa.history;
    assert(!first.poisoned&&first.fog&&w.d.imageCalls==2);
    assert(!bank.light[0].view&&!bank.light[1].view&&bank.distance[0].view&&!bank.distance[1].view);
    const auto prior=bank.distance[0].view;
    w.submit(a);
    auto second=w.draw(b,2,false);
    assert(!second.poisoned&&second.fogWeight==.85f&&w.d.imageCalls==4);
    w.submit(b);
    // Lighting starts after fog. Keep the existing distance image even
    // when the first light allocation fails.
    auto history=w.d.host.temporal.submitted.light;
    w.d.failImageAt=5;
    assert(!historyWriteTargets(&w.d,bank,history,bank.light,true));
    assert(bank.distance[0].view==prior&&!bank.light[0].view&&!w.d.released);
    const auto lit=w.draw(a,3);
    assert(!lit.lightWeight&&lit.fogWeight==.85f&&!lit.poisoned&&w.d.imageCalls==6);
    w.submit(a);
    const auto next=w.draw(b,4);
    assert(next.lightWeight==.75f&&next.fogWeight==.85f&&!next.poisoned&&w.d.imageCalls==7);
    w.submit(b);

    World retry;
    HostHistoryImages fresh{};
    fresh.id=1;fresh.w=raw.w;fresh.h=raw.h;
    nlvk::TemporalHistory::Light state{};
    retry.d.failImageAt=2;
    assert(!historyWriteTargets(&retry.d,fresh,state,fresh.light,true));
    assert(!fresh.light[0].view&&!fresh.distance[0].view&&retry.d.released==1);
    assert(historyWriteTargets(&retry.d,fresh,state,fresh.light,true));
    assert(fresh.light[0].view&&fresh.distance[0].view&&!fresh.light[1].view&&!fresh.distance[1].view);
    hostFreeImage(&retry.d,fresh.light[0]);hostFreeImage(&retry.d,fresh.distance[0]);
}

void waterNormals(){
    World w;
    w.resize(w.fa);
    StaticSunFrame sun;
    sun.modelNormals=&actorNormals;
    WorldLightingFrame lighting;
    for(const auto* bottom:{static_cast<const HostTarget*>(nullptr),static_cast<const HostTarget*>(&volume)}){
        lighting.bottom=bottom;
        assert(worldLightingNormals(&w.d,a,w.fa,w.state,w.settings,sun,lighting));
        const auto& drawn=w.d.records[a];
        assert(drawn.normalDepth==lighting.receiverDepth(w.fa).view);
        assert(drawn.modelNormals&&drawn.normalModel==actorNormals.view);
    }
    sun.modelNormals=nullptr;
    assert(worldLightingNormals(&w.d,a,w.fa,w.state,w.settings,sun,lighting)&&!w.d.records[a].modelNormals);
}

void distanceCases(){
    World w;
    w.draw(a,1);
    const auto both=drawFogTemporal(&w.d,a,w.fa,FogHistoryKind::Imported,w.state,w.settings,volume,false);
    assert(both&&w.d.records[a].distancePasses==1);
    auto smaller=volume;
    --smaller.w;
    assert(!drawFogTemporal(&w.d,a,w.fa,FogHistoryKind::Regional,w.state,w.settings,smaller,false));
    assert(w.fa.history->w==raw.w&&w.d.records[a].distancePasses==1);
    w.submit(a);
    const auto fogOnly=w.draw(b,2,false);
    assert(fogOnly.fog&&fogOnly.distancePasses==1&&!fogOnly.poisoned);
    w.submit(b);
    const auto back=w.draw(a,3);
    assert(!back.lightWeight&&back.fogWeight==.85f&&back.distancePasses==1&&!back.poisoned);
    w.submit(a);
    const auto wet=w.draw(b,4,true,true,true);
    assert(wet.lightWeight==.75f&&!wet.fog&&!wet.poisoned);
    w.submit(b);
    const auto dry=w.draw(a,5);
    assert(dry.lightWeight==.75f&&!dry.fogWeight&&!dry.poisoned);
    w.submit(a);
    ++raw.w;++volume.w;
    w.resize(w.fb);
    const auto resized=w.draw(b,6);
    assert(!resized.lightWeight&&!resized.fogWeight&&!resized.poisoned);
    w.discard(b);
    w.resize(w.fa);
    const auto again=w.draw(a,7);
    assert(!again.lightWeight&&!again.fogWeight&&!again.poisoned);
    w.submit(a);
    --raw.w;--volume.w;
    w.resize(w.fa);
    w.resize(w.fb);
    w.d.failImage=true;
    const auto noTargets=w.draw(a,8,false);
    assert(!noTargets.fog&&!noTargets.poisoned);
    w.submit(a);
    w.d.failImage=false;
    const auto retry=w.draw(b,9);
    assert(retry.light&&retry.fog&&!retry.lightWeight&&!retry.fogWeight&&!retry.poisoned);
}

bool recreatedTargets(){
    World w;
    for(unsigned frame=1;frame<=8;++frame){
        const auto pass=w.draw(a,frame);
        if(pass.poisoned||(frame>1&&(!pass.lightWeight||!pass.fogWeight)))return false;
        w.submit(a);
        w.resize(w.fa); // Every frame gets new source images and a new owner.
    }
    return w.d.imageCalls==6&&w.d.host.historyBanks.size()==1;
}

// Another thread may observe a signalled fence and tear down the targets
// before the submit wrapper has published its successful driver result.
template<class Batch> void sourceGoneDuringSubmit(){
    World w;
    auto& d=w.d;
    auto& t=d.host.temporal;
    w.fa.world.key.color=31;
    w.fa.sourceFramebuffer=41;
    w.draw(a,1);
    const auto bank=t.recording.lastBank;
    d.host.frames.emplace_back(w.fa.world.key,std::move(w.fa));
    w.fa={};
    const Batch batch{};
    const auto result=hostSubmitHistory(&d,q1,1,&batch,[](auto cb){return cb==a;},[&](uint32_t count,const Batch* submitted){
        assert(count==1&&submitted==&batch);
        auto& writes=d.records[a].writes;
        d.executed.insert(writes.begin(),writes.end());
        hostForgetHistoryPass(&d,41,0);
        assert(hostForget(&d,31,0)==1&&t.owner.load()==a&&!t.submitted.lastBank);
        assert(!d.released&&!t.begin(&d,b,true));
        return VK_SUCCESS;
    });
    assert(result==VK_SUCCESS&&!t.owner.load()&&t.submitted.lastBank==bank&&t.submitted.light.produced==1);
    const auto next=w.draw(b,2);
    assert(!next.poisoned&&next.lightWeight&&next.fogWeight);
    w.submit(b);
}

// The driver's fence can wake a pool worker before the outer submit returns.
// Recycling the raw handle must not let either submit publish a newer bank.
template<class Batch> bool earlyReset(){
    unsigned admitted=0,wrong=0,pinErrors=0;
    for(bool failed:{false,true})for(unsigned mode=0;mode<3;++mode){
        World w;
        auto& d=w.d;
        auto& t=d.host.temporal;
        currentDevice=&d;
        d.waterCommandPools[a]=11;
        w.fa.world.key.color=31;
        w.fa.sourceFramebuffer=41;
        w.draw(a,1);
        const auto bank=t.recording.lastBank;
        t.recording.sunSlot=1;
        t.recording.sunHandoff=t.shadows.begin({},{true,40});
        d.host.frames.emplace_back(w.fa.world.key,std::move(w.fa));w.fa={};
        const auto pin=[&]{
            d.host.timer.owner[0]=a;
            d.host.hiddenWater.slots[0].owner=a;
            d.skyTextures.flashSlots[0].recordedCb=a;
            d.skyTextures.visReadback[0].recordedCb=a;
            d.host.tideglassSky.recording.cb=a;
            d.host.tideglassRipples.grids[0].recording.cb=a;
        };
        d.host.timer.owner[1]=b;
        pin();
        const auto owns=[](auto cb){return cb==a;};
        const Batch batch{};
        const auto result=hostSubmitHistory(&d,q1,1,&batch,owns,[&](uint32_t,const Batch*){
            if(mode==0)assert(ResetCommandBuffer(a,0)==VK_SUCCESS);
            if(mode!=0)hostForgetHistoryPass(&d,41,0);
            if(mode==1){
                assert(ResetCommandPool(d.handle,11,0)==VK_SUCCESS);
                assert(!d.host.timer.owner[0]&&!d.skyTextures.flashSlots[0].recordedCb);
                pin(); // A now names a different recording.
            }
            assert(hostForget(&d,31,0)==1);
            if(auto *next=t.begin(&d,mode==1?a:b,true)){
                ++admitted;
                next->sunSlot=2;
                next->sunHandoff=t.shadows.begin({},{true,60});
            }
            if(mode==1){
                unsigned called=0;
                assert(hostSubmitHistory(&d,q2,1,&batch,owns,[&](uint32_t n,const Batch* p){
                    ++called;assert(n==1&&p==&batch);return VK_SUCCESS;
                })==VK_SUCCESS);
                if(called!=1||t.lastUse||!t.submitting.load())++wrong;
            }
            return failed?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
        });
        assert(result==(failed?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS));
        const auto expected=(mode==1||(mode==2&&!failed))?a:VK_NULL_HANDLE;
        if(d.host.timer.owner[1]!=b||d.host.timer.owner[0]!=expected||d.host.hiddenWater.slots[0].owner!=expected||
           d.skyTextures.flashSlots[0].recordedCb!=expected||d.skyTextures.visReadback[0].recordedCb!=expected||
           d.host.tideglassSky.recording.cb!=expected||d.host.tideglassRipples.grids[0].recording.cb!=expected)++pinErrors;
        if(t.owner.load()||t.submitting.load()||t.lastUse!=unsigned(!failed)||
           t.submitted.sunSlot!=unsigned(!failed)||t.submitted.lastBank!=(failed?0:bank)||
           t.shadows.hideTerrain()==failed||t.shadows.blob()!=(failed?nlvk::ShadowHandoff::Native:40u)||
           d.host.historyBanks.size()!=unsigned(!failed))++wrong;
        if(!t.begin(&d,b,true))++wrong;
        w.discard(b);
        currentDevice=nullptr;
    }
    std::fprintf(stderr,"Early reset submit%d: overlapping recordings=%u incorrect publications=%u pin errors=%u\n",
                 std::is_same_v<Batch,VkSubmitInfo>?1:2,admitted,wrong,pinErrors);
    return !admitted&&!wrong&&!pinErrors;
}

void sourcePassLifetime(){
    for(bool pass:{false,true}){
        World w;
        auto& d=w.d;
        auto& t=d.host.temporal;
        auto source=[&](uint64_t serial,uint64_t fb,uint64_t rp){
            // Same views and host frame can serve distinct framebuffers.
            w.fa.sourceFramebuffer=fb;w.fa.sourcePass=rp;
            w.draw(a,serial);
        };
        source(1,11,101);w.submit(a);
        source(2,12,102);
        source(3,13,103);
        w.submit(a,q1,true);
        d.host.timer.owner[0]=a;
        d.host.timer.owner[1]=b;
        d.skyTextures.flashSlots[0].recordedCb=a;
        d.host.tideglassRipples.grids[0].recording.cb=a;
        hostForgetHistoryPass(&d,11,0);
        hostForgetHistoryPass(&d,0,101);
        assert(t.owner.load()==a&&d.host.timer.owner[0]==a);
        hostForgetHistoryPass(&d,pass?0:12,pass?103:0);
        assert(!t.owner.load()&&t.submitted.light.produced==1);
        assert(!d.host.timer.owner[0]&&d.host.timer.owner[1]==b);
        assert(!d.skyTextures.flashSlots[0].recordedCb&&!d.host.tideglassRipples.grids[0].recording.cb);
        const auto next=w.draw(b,2);
        assert(t.owner.load()==b&&!next.poisoned&&next.lightWeight&&next.fogWeight);
        w.submit(b);
    }
}

// Two cached source pairs for one primary. Destroying any resource used in
// the current recording invalidates it, even if it never reached the queue.
void sourceLifetime(){
    auto cache=[](World& w,uint64_t serial,uint64_t base){
        auto& f=w.fa;
        f.world.key.color=base;f.world.key.depth=base+1;
        f.world.colorImage=base+2;f.world.key.depthImage=base+3;
        w.draw(a,serial);
        w.d.host.frames.emplace_back(f.world.key,std::move(f));
        f={};
    };
    for(unsigned resource=0;resource<4;++resource){
        World w;
        auto& t=w.d.host.temporal;
        w.draw(b,1);w.submit(b);
        const auto bank=t.submitted.lastBank;
        cache(w,2,10);cache(w,3,20);
        if(resource&1)w.submit(a,q1,true);
        w.d.host.timer.owner[0]=a;
        w.d.host.timer.owner[1]=b;
        assert(!hostForget(&w.d,99,0)&&t.owner.load()==a);
        const auto freed=hostForget(&w.d,resource<2?10+resource:0,resource>=2?10+resource:0);
        assert(freed==1&&!t.owner.load()&&t.submitted.lastBank==bank&&t.submitted.light.produced==1);
        assert(!w.d.host.timer.owner[0]&&w.d.host.timer.owner[1]==b);
        const auto next=w.draw(b,2);
        assert(!next.poisoned&&next.lightWeight&&next.fogWeight&&t.owner.load()==b);
        assert(hostForget(&w.d,20,0)==1&&t.owner.load()==b);
        w.submit(b);
    }
    for(bool submitted:{false,true}){
        World w;
        auto& t=w.d.host.temporal;
        cache(w,1,10);
        if(submitted)w.submit(a);else w.discard(a);
        cache(w,2,20);
        w.submit(a,q1,true);
        // Same handle and extent, but the old source is not part of this retry.
        assert(hostForget(&w.d,10,0)==1&&t.owner.load()==a);
        w.submit(a);
        assert(hostForget(&w.d,0,22)==1&&!t.owner.load()&&t.lastUse==1u+submitted);
        const auto next=w.draw(b,3);
        assert(!next.poisoned&&next.lightWeight&&next.fogWeight);
    }
    World skipped;
    skipped.fa.world.key.w+=2; // The request acquires ownership before the size check.
    cache(skipped,1,10);
    assert(!skipped.d.host.frames.front().second.history&&skipped.d.host.temporal.owner.load()==a);
    assert(hostForget(&skipped.d,10,0)==1&&!skipped.d.host.temporal.owner.load());
}

void bankLifetime(){
    World w;
    w.draw(a,1);w.submit(a);
    w.draw(b,2);w.submit(b);
    assert(w.fa.history==w.fb.history&&w.fa.history->frames==2);
    w.resize(w.fa);
    assert(!w.d.released&&w.fb.history->frames==1);
    const auto id=w.fb.history->id;
    w.resize(w.fb);
    assert(!w.d.released&&w.d.host.historyBanks.size()==1);
    hostPruneHistoryBanks(&w.d,0);
    assert(w.d.released==6&&w.d.host.historyBanks.empty());
    w.d.nextView=100; // Deliberately recycle the old Vulkan handles.
    const auto reused=w.draw(a,3);
    assert(w.fa.history->id!=id&&!reused.poisoned&&!reused.lightWeight&&!reused.fogWeight);
    w.discard(a);
    assert(w.fa.history&&w.fa.history->frames==1&&w.d.released==6);
}

template<class Batch>
void replaceIdleBank(){
    World w;
    const auto original=raw;
    raw.w=volume.w=1920;raw.h=volume.h=1080;
    w.resize(w.fa);
    w.draw(a,1);w.submit<Batch>(a);
    raw=original;volume.w=raw.w;volume.h=raw.h;
    w.resize(w.fa); // The last 4K framebuffer is gone.
    assert(!w.d.released&&w.d.host.historyBanks.size()==1);
    const auto current=w.draw(b,2);
    assert(!current.lightWeight&&!current.fogWeight&&!current.poisoned);
    w.submit<Batch>(b,q1,true);
    assert(!w.d.released&&w.d.host.historyBanks.size()==2);
    w.submit<Batch>(b);
    // The new framebuffer can remain live indefinitely.
    assert(w.d.released==3&&w.d.host.historyBanks.size()==1); // Only the first write to the old extent.
    const auto next=w.draw(b,3);
    assert(next.lightWeight&&next.fogWeight&&!next.poisoned);
    w.submit<Batch>(b);
}

bool alternatingSizes(){
    // Two live framebuffer sizes. A different sequence of images for each
    // visit would also grow the framebuffer and descriptor caches forever.
    World w;
    const auto original=raw;
    for(unsigned i=0;i<200;++i){
        const auto cb=(i&1)?a:b;
        auto& key=(cb==a?w.fa:w.fb).world.key;
        key.w=cb==a?3840:641;key.h=cb==a?2160:481;
        raw.w=volume.w=key.w/2;raw.h=volume.h=key.h/2;
        const auto current=w.draw(cb,i+1);
        assert(!current.poisoned&&!current.lightWeight&&!current.fogWeight&&current.distancePasses==1);
        w.submit(cb);
    }
    raw=original;volume.w=raw.w;volume.h=raw.h;
    const auto allocated=w.d.nextView-100;
    assert(w.d.host.historyBanks.size()==2&&!w.d.released);
    std::fprintf(stderr,"History images for two live extents in 200 passes: %llu\n",(unsigned long long)allocated);
    return allocated==6; // Every switch resets acceptance. Neither extent reads its other slot.
}

static void commandPayloads(){
    struct Sink {
        unsigned calls=0;
        void CmdBindDescriptorSets(VkCommandBuffer,VkPipelineBindPoint point,VkPipelineLayout layout,
            uint32_t first,uint32_t count,const VkDescriptorSet* sets,uint32_t n,const uint32_t* offsets){
            assert(point==VK_PIPELINE_BIND_POINT_GRAPHICS&&layout==5&&first==1&&count==2&&sets[1]==19);
            assert(n==1&&offsets[0]==32);++calls;
        }
        void CmdPushConstants(VkCommandBuffer,VkPipelineLayout layout,VkShaderStageFlags stages,
                              uint32_t off,uint32_t size,const void* bytes){
            assert(layout==1&&stages==2&&!off&&size==128&&static_cast<const unsigned char*>(bytes)[127]==17);
            ++calls;
        }
        void CmdBindVertexBuffers(VkCommandBuffer,uint32_t first,uint32_t n,const VkBuffer* b,const VkDeviceSize* o){
            assert(first==3&&n==2&&b[0]==71&&b[1]==72&&o[0]==32&&o[1]==64);++calls;
        }
        void (*CmdBindVertexBuffers2)(VkCommandBuffer,uint32_t,uint32_t,const VkBuffer*,const VkDeviceSize*,
                                      const VkDeviceSize*,const VkDeviceSize*)=nullptr;
        decltype(CmdBindVertexBuffers2) CmdBindVertexBuffers2EXT=nullptr;
        void CmdSetScissor(VkCommandBuffer,uint32_t first,uint32_t n,const VkRect2D* sc){
            assert(n==1&&first==2&&sc->extent.height==42);++calls;
        }
        void CmdSetViewport(VkCommandBuffer,uint32_t first,uint32_t n,const VkViewport* vp){
            assert(n==1&&first==1&&vp->height==-7);++calls;
        }
    } sink;
    using Cmd=nlvk::ReplayCommand<Sink>;
    std::vector<Cmd> saved;
    Cmd run;
    assert(!run);
    {
        VkBuffer buffers[]={71,72};
        VkDeviceSize offsets[]={32,64},sizes[]={101,102},strides[]={11,12};
        VkDescriptorSet sets[]={18,19};
        uint32_t dynamic=32;
        unsigned char constants[128]{};constants[127]=17;
        assert(Cmd::bindSets(run,VK_PIPELINE_BIND_POINT_GRAPHICS,5,1,2,sets,1,&dynamic));
        saved.push_back(run);
        assert(Cmd::pushConstants(run,1,2,0,sizeof constants,constants));
        saved.push_back(run);
        assert(!Cmd::pushConstants(run,1,2,0,129,constants));
        assert(!Cmd::bindVertices(run,0,Cmd::MaxVertices+1,buffers,offsets));
        assert(Cmd::bindVertices(run,3,2,buffers,offsets));
        saved.push_back(run);
        for(unsigned i=0;i<4;++i){
            assert(Cmd::bindVertices(run,i,2,buffers,offsets,true,i&1?sizes:nullptr,i&2?strides:nullptr));
            saved.push_back(run);
        }
        buffers[0]=offsets[1]=sizes[1]=strides[0]=dynamic=sets[1]=constants[127]=0;
        saved.emplace_back(Cmd::Viewport{1,{0,0,12,-7,0,1}});
        saved.emplace_back(Cmd::Scissor{2,{{0,0},{22,42}}});
        saved.emplace_back([owned=std::vector<int>{7,8}](Sink* s,VkCommandBuffer){assert(owned[1]==8);++s->calls;});
    }
    static unsigned extended;
    const auto submit=+[](VkCommandBuffer,uint32_t first,uint32_t n,const VkBuffer* b,const VkDeviceSize* o,
                          const VkDeviceSize* sizes,const VkDeviceSize* strides){
        assert(n==2&&b[0]==71&&o[1]==64);
        assert((first&1)?sizes&&sizes[1]==102:!sizes);
        assert((first&2)?strides&&strides[0]==11:!strides);
        ++extended;
    };
    const auto copy=saved;
    saved.clear();
    for(unsigned i=0;i<2;++i){
        sink.CmdBindVertexBuffers2=i?submit:nullptr;
        sink.CmdBindVertexBuffers2EXT=i?nullptr:submit;
        for(const auto& item:copy){assert(item);item(&sink,nullptr);}
    }
    assert(extended==8&&sink.calls==12);
}

int main(){
    commandPayloads();
    World normal;
    auto first=normal.draw(a,1);
    assert(!first.poisoned&&!first.lightWeight&&!first.fogWeight&&first.distancePasses==1);
    normal.submit(a);
    auto good=normal.draw(b,2);
    assert(!good.poisoned&&good.lightWeight==.75f&&good.fogWeight==.85f&&good.previousView==1);
    World reset;
    reset.draw(a,1);
    reset.discard(a);
    auto after=reset.draw(b,2);
    World overlap;
    overlap.draw(a,1);
    auto early=overlap.draw(b,2);
    overlap.submit(b);
    const bool lifecycle=lifecycleCases();
    const bool journals=journalCases();
    const bool froxels=froxelCases<World>(a,b);
    const bool compute=computeRecovery();
    submissionCases();
    lampSubmission<VkSubmitInfo>();
    lampSubmission<VkSubmitInfo2>();
    futureSignal();
    framesInFlight(false);
    framesInFlight(true);
    deferredTargets();
    waterNormals();
    distanceCases();
    assert(recreatedTargets());
    mirrorPinResets();
    sourceLifetime();
    sourcePassLifetime();
    sourceGoneDuringSubmit<VkSubmitInfo>();
    sourceGoneDuringSubmit<VkSubmitInfo2>();
    const bool reset1=earlyReset<VkSubmitInfo>();
    const bool reset2=earlyReset<VkSubmitInfo2>();
    bankLifetime();
    replaceIdleBank<VkSubmitInfo>();
    replaceIdleBank<VkSubmitInfo2>();
    assert(alternatingSizes());
    std::fprintf(stderr,"Discarded writer: poisoned=%d light=%.2f fog=%.2f; B submitted first: poisoned=%d light=%.2f fog=%.2f\n",
                 after.poisoned,after.lightWeight,after.fogWeight,early.poisoned,early.lightWeight,early.fogWeight);
    return !reset1||!reset2||!compute||!lifecycle||!journals||!froxels||after.poisoned||after.lightWeight||after.fogWeight||early.poisoned||early.lightWeight||early.fogWeight;
}
