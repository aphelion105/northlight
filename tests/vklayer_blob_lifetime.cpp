// Real blob upload, descriptor, pipeline and recording paths with a CPU-only Vulkan dispatch.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include "blob_shadow.h"
struct Device;
#include "blob_shadow_state.h"
#include "shadow_handoff.h"
#include "vklayer_descriptor_state.h"

// Only fail host bookkeeping after the fake driver has made the sets.
static unsigned failAllocation=0;
void* operator new(std::size_t n){
    if(failAllocation&&!--failAllocation)throw std::bad_alloc();
    if(void* p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept{std::free(p);}
unsigned failures=0;
#define CHECK(expr) do{if(!(expr)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr);++failures;}}while(false)
std::mutex objectLock,aoLock;
std::atomic<uint64_t> deviceEpoch{1};
std::atomic<bool> layerEffectsOn{true};
bool shadowsFamilyOn(){return true;}
bool lightsFamilyOn(){return false;}
bool stockMaterialsStartup=false;
bool screenWeatherFamilyOn(){return false;}
bool skyFamilyOn(){return false;}
bool tideglassFamilyOn(){return false;}
uint64_t hid(uint64_t id){return id;}
void logf(const char*,...){}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
namespace nlvk {
enum class Family {Shadows};
struct CpuFamilyScope {explicit CpuFamilyScope(Family){}};
struct AoSettings {
    bool actorShadows=true;
    struct {bool blobShadows=true;unsigned blobStrength=40;} shadow;
    unsigned staticShadows=100;
    bool provider=true,live=true,masks=true,debug=false,weather=false;
    struct {bool on=false;} lights,gi;
};
bool hideOriginalTerrainShadows(const AoSettings& s,bool owns){return s.provider&&(!s.staticShadows||owns);}
}
nlvk::AoSettings aoSettings;
struct BlobDraw {bool skip=false;VkPipeline faint=0,original=0;};
struct Textures {std::unordered_set<VkImage> images;VkDescriptorSet starSet=0,canopySet=0;};
struct View {VkImage image;};
struct SetBinding {uint32_t binding;VkDescriptorType type;VkBuffer buffer;VkDeviceSize offset,range;};
constexpr VkImage Image=1;
constexpr VkImageView Decal=2,Other=3;
constexpr VkPipeline Original=4,Missing=5;
constexpr VkDescriptorSet Set=6,Plain=7;
constexpr VkDescriptorPool First=20,Second=21;
constexpr VkCommandPool Pool=8;
constexpr VkBuffer Pixels=9,TaggedRows=10,PlainRows=11;
struct Device {
    struct {struct {nlvk::ShadowHandoff shadows;} temporal;} host;
    VkDevice handle=reinterpret_cast<VkDevice>(this);
    blobshadow::State blobShadow;
    struct {Textures textures;} weatherLens;
    Textures skyTextures,liquidTextures;
    std::unordered_map<VkImageView,View> views{{Decal,{Image}},{Other,{99}}};
    std::unordered_map<VkDescriptorSet,std::vector<SetBinding>> sets;
    DescriptorLifetime descriptorSets;
    std::atomic<VkDescriptorSet> lastSet3{0};
    struct {std::vector<VkDescriptorSet> cullSets;} pointCubes;
    struct Witness {VkDescriptorSet bindless{};struct {VkDescriptorSet records{};} call;};
    struct {
        std::unordered_map<VkDescriptorSet,std::unordered_map<uint32_t,VkImageView>> descriptors,allDescriptors;
        struct {Witness witness;} read;
    } aurora;
    VkResult result=VK_SUCCESS;
    std::function<void()> reuse;
    unsigned destroyed=0;
    VkResult AllocateDescriptorSets(VkDevice,const VkDescriptorSetAllocateInfo* info,VkDescriptorSet* out){
        for(unsigned i=0;i<info->descriptorSetCount;++i)out[i]=Set+i;
        return result;
    }
    VkResult FreeDescriptorSets(VkDevice,VkDescriptorPool,uint32_t,const VkDescriptorSet*){if(reuse)reuse();return result;}
    VkResult ResetDescriptorPool(VkDevice,VkDescriptorPool,VkDescriptorPoolResetFlags){if(reuse)reuse();return result;}
    void DestroyDescriptorPool(VkDevice,VkDescriptorPool,const VkAllocationCallbacks*){++destroyed;}
    VkPipeline twin;
    unsigned released=0;
    explicit Device(VkPipeline p):twin(p){}
    VkResult CreateShaderModule(VkDevice,const VkShaderModuleCreateInfo*,const VkAllocationCallbacks*,VkShaderModule* out){
        *out=80;return VK_SUCCESS;
    }
    void DestroyShaderModule(VkDevice,VkShaderModule,const VkAllocationCallbacks*){}
    VkResult createNorthlightPipeline(const VkGraphicsPipelineCreateInfo& info,VkPipeline* out){
        CHECK(info.pStages[0].module==80);
        *out=twin;return VK_SUCCESS;
    }
    void DestroyPipeline(VkDevice owner,VkPipeline pipeline,const VkAllocationCallbacks*){
        CHECK(owner==handle&&pipeline==twin);
        bool outside=false;
        std::thread([&]{std::unique_lock<std::mutex> g(objectLock,std::try_to_lock);outside=g.owns_lock();}).join();
        CHECK(outside);
        ++released;
    }
};
bool pixelsReadable=true;
const unsigned char* bufferBytes(Device*,VkBuffer src,VkDeviceSize offset,size_t bytes){
    static const uint32_t tagged[4]={5},ordinary[4]={9};
    if(offset==16+128&&bytes==sizeof tagged&&(src==TaggedRows||src==PlainRows))
        return reinterpret_cast<const unsigned char*>(src==TaggedRows?tagged:ordinary);
    static const auto reference=NorthlightShadowBlobModel::referencePixels();
    return pixelsReadable&&src==Pixels&&!offset&&bytes<=reference.size()?reference.data():nullptr;
}
#include "blob_shadow.inl"
Device* deviceOf(VkDevice device){return reinterpret_cast<Device*>(device);}
#include "vklayer_descriptor_lifetime.inl"

void allocate(Device* dev,VkDescriptorPool pool,unsigned count=1){
    const VkDescriptorSetLayout layouts[]={1,1};
    VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,pool,count,layouts};
    VkDescriptorSet out[2]{};
    CHECK(AllocateDescriptorSets(dev->handle,&info,out)==VK_SUCCESS&&out[0]==Set&&(count==1||out[1]==Plain));
}

void makePipeline(Device* dev){
    // A fragment entry point storing a vec4 at location zero. Use the actual fade rewriter.
    const uint32_t shader[]={
        0x07230203,0x10000,0,10,0, 0x20011,1, 0x3000e,0,1,
        0x6000f,4,1,0x6e69616d,0,7, 0x30010,1,7, 0x40047,7,30,0,
        0x20013,2, 0x30021,3,2, 0x30016,4,32, 0x40017,5,4,4, 0x40020,6,3,5,
        0x4003b,6,7,3, 0x3002e,5,8, 0x50036,2,1,0,3, 0x200f8,9, 0x3003e,7,8, 0x100fd,0x10038
    };
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.pCode=shader;module.codeSize=sizeof shader;
    VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stage.stage=VK_SHADER_STAGE_FRAGMENT_BIT;stage.module=70;stage.pName="main";
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable=VK_TRUE;blend.srcColorBlendFactor=VK_BLEND_FACTOR_DST_COLOR;
    VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color.attachmentCount=1;color.pAttachments=&blend;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount=1;info.pStages=&stage;info.pColorBlendState=&color;
    blobModule(dev,&module,stage.module);
    blobPipeline(dev,Original,info);
    blobModuleGone(dev,stage.module);
    stage.module=71; // no code available for a twin
    blobPipeline(dev,Missing,info);
}
void upload(Device* dev,unsigned mip=0,unsigned width=32,VkBuffer src=Pixels){
    VkBufferImageCopy copy{};
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,mip,0,1};
    copy.imageExtent={width,32u>>mip,1};
    const auto owner=reinterpret_cast<VkCommandBuffer>(100);
    blobAllocateLocked(dev,Pool+3,owner);
    blobUpload(dev,owner,src,Image,1,&copy);
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};info.commandBufferCount=1;info.pCommandBuffers=&owner;
    CHECK(blobSubmit(dev,1,&info,[]{return VK_SUCCESS;})==VK_SUCCESS);
    blobFreeLocked(dev,1,&owner);
}
void makeImage(Device* dev){
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType=VK_IMAGE_TYPE_2D;image.extent={32,32,1};image.format=VK_FORMAT_R8G8B8A8_UNORM;
    image.mipLevels=2;image.arrayLayers=1;image.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
    blobImageCreated(dev,Image,image);
    upload(dev);
}
void write(Device* dev,VkDescriptorSet set,VkImageView view,VkCommandBuffer push=nullptr){
    VkDescriptorImageInfo image{0,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet=set;w.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;w.descriptorCount=1;w.pImageInfo=&image;
    if(push)blobPush(dev,push,0,1,&w);
    else blobDescriptors(dev,1,&w,0,nullptr);
}
void bindDraw(Device* dev,VkCommandBuffer cb,VkDescriptorSet set=Set){
    blobBindPipeline(dev,cb,Original);
    blobBindSets(dev,cb,0,1,&set);
}
void init(Device* dev,VkCommandBuffer cb){
    {std::lock_guard<std::mutex> lock(objectLock);blobAllocateLocked(dev,Pool,cb);}
    dev->host.temporal.shadows.publish(beginShadowHandoff(dev,aoSettings,false,true));
    makeImage(dev);makePipeline(dev);
    allocate(dev,First,2);write(dev,Set,Decal);write(dev,Plain,Other);
    bindDraw(dev,cb);
}
bool fades(Device* dev,VkCommandBuffer cb){
    const auto hit=[&](BlobDraw d){return !d.skip&&d.faint==dev->twin&&d.original==Original;};
    return hit(blobDraw(dev,cb,0,3))&&hit(blobIndirect(dev,cb,1));
}
bool native(Device* dev,VkCommandBuffer cb){
    const auto keep=[](BlobDraw d){return !d.skip&&!d.faint;};
    return keep(blobDraw(dev,cb,0,3))&&keep(blobIndirect(dev,cb,1));
}
void recordReplacement(Device& d,VkCommandBuffer cb){
    constexpr VkDescriptorSet slots=61,records=62,source=63;
    const VkDescriptorSet list[]={slots,records};
    bindDraw(&d,cb,Plain);blobBindSets(&d,cb,2,2,list);
    const VkDescriptorImageInfo decal{1,Decal,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet=slots;w.dstArrayElement=5;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.descriptorCount=1;w.pImageInfo=&decal;blobDescriptors(&d,1,&w,0,nullptr);
    // Record A selects slot 5. B selects a different texture in the same bindless set.
    constexpr auto storage=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    d.sets[records]={{0,storage,TaggedRows,16,160}};
    d.sets[source]={{0,storage,PlainRows,16,160}};
    CHECK(blobDraw(&d,cb,0,3).faint==d.twin&&!blobIndirect(&d,cb,1).faint);
    VkCopyDescriptorSet copy{VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
    copy.srcSet=source;copy.dstSet=records;copy.descriptorCount=1;
    blobDescriptors(&d,0,nullptr,1,&copy);CHECK(native(&d,cb));

    const VkDescriptorBufferInfo rows[]={{PlainRows,16,160},{TaggedRows,16,160}};
    w.dstSet=source;w.dstArrayElement=0;w.descriptorType=storage;w.pImageInfo=nullptr;w.pBufferInfo=&rows[1];
    blobDescriptors(&d,1,&w,1,&copy);CHECK(blobDraw(&d,cb,0,3).faint==d.twin);
    VkDescriptorUpdateTemplateEntry entry{0,0,1,storage,sizeof(rows[0]),sizeof(rows[0])};
    VkDescriptorUpdateTemplateCreateInfo t{VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO};
    t.descriptorUpdateEntryCount=1;t.pDescriptorUpdateEntries=&entry;
    blobTemplateCreated(&d,54,t);
    const VkDescriptorBufferInfo reverse[]={rows[1],rows[0]};
    blobTemplateUpdate(&d,records,54,reverse);CHECK(native(&d,cb));
    blobTemplateUpdate(&d,records,54,rows);CHECK(blobDraw(&d,cb,0,3).faint==d.twin);
    // Both inserting a set and growing its binding list can fail. The
    // observer must return to the hook so it can forward the client's update.
    for(unsigned path=0;path<3;++path)for(bool existing:{false,true}){
        d.sets.erase(records);
        if(existing)d.sets.try_emplace(records);
        const auto update=[&]{
            if(path==0){auto direct=w;direct.dstSet=records;blobDescriptors(&d,1,&direct,0,nullptr);}
            if(path==1)blobDescriptors(&d,0,nullptr,1,&copy);
            if(path==2)blobTemplateUpdate(&d,records,54,rows);
        };
        failAllocation=1;
        try{update();}catch(const std::bad_alloc&){CHECK(false && "buffer observation threw");}
        CHECK(!failAllocation);failAllocation=0;
        CHECK(native(&d,cb));
        update();CHECK(blobDraw(&d,cb,0,3).faint==d.twin);
    }
    // Losing a template after inserting its key must invalidate previous
    // buffer evidence on an update, rather than silently observe zero writes.
    for(unsigned fail:{1u,2u}){
        blobTemplateGone(&d,54);
        failAllocation=fail;
        try{blobTemplateCreated(&d,54,t);}catch(const std::bad_alloc&){CHECK(false && "template observation threw");}
        CHECK(!failAllocation);failAllocation=0;
        blobTemplateUpdate(&d,records,54,reverse);CHECK(native(&d,cb));
        blobTemplateGone(&d,54);blobTemplateCreated(&d,54,t);
        blobTemplateUpdate(&d,records,54,rows);CHECK(blobDraw(&d,cb,0,3).faint==d.twin);
    }
    blobTemplateGone(&d,54);
    copy.dstArrayElement=1; // a different destination element leaves the tracked row alone
    blobDescriptors(&d,0,nullptr,1,&copy);CHECK(blobDraw(&d,cb,0,3).faint==d.twin);
    copy.dstArrayElement=0;
    copy.srcArrayElement=1; // the observer cannot prove the contents of another array element
    blobDescriptors(&d,0,nullptr,1,&copy);CHECK(native(&d,cb));

    auto& known=d.aurora.descriptors[slots];auto& all=d.aurora.allDescriptors[slots];
    known[5]=known[6]=all[5]=all[6]=Decal;
    entry={0,5,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,0,sizeof(VkDescriptorImageInfo)};
    blobTemplateCreated(&d,55,t);
    blobTemplateUpdate(&d,slots,55,&decal);CHECK(known.count(5)&&all.count(5));
    const VkDescriptorImageInfo other{1,Other,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    blobTemplateUpdate(&d,slots,55,&other);blobTemplateGone(&d,55);
    CHECK(!known.count(5)&&!all.count(5)&&known.count(6)&&all.count(6));
    blobBindSets(&d,cb,2,2,nullptr);bindDraw(&d,cb);
}
void descriptorLifetime(Device& a,Device& b,VkCommandBuffer x,VkCommandBuffer y){
    auto& witness=a.aurora.read.witness;
    const auto tag=[&]{
        write(&a,Set,Decal);a.sets[Set]={};a.pointCubes.cullSets={Set};
        a.aurora.descriptors[Set][0]=a.aurora.allDescriptors[Set][0]=Decal;
        a.lastSet3=a.skyTextures.starSet=a.skyTextures.canopySet=witness.bindless=witness.call.records=Set;
    };
    const auto check=[&](bool live){
        CHECK(a.sets.count(Set)==live&&a.aurora.descriptors.count(Set)==live&&a.aurora.allDescriptors.count(Set)==live);
        CHECK((a.lastSet3==Set)==live&&(a.skyTextures.starSet==Set)==live&&(!a.pointCubes.cullSets.empty())==live);
        CHECK((a.skyTextures.canopySet==Set)==live);
        CHECK((witness.bindless==Set)==live&&(witness.call.records==Set)==live);
        bindDraw(&a,x);CHECK(live?fades(&a,x):native(&a,x));
        bindDraw(&b,y);CHECK(fades(&b,y));
    };
    a.sets[Plain]={};tag();
    a.result=VK_ERROR_OUT_OF_HOST_MEMORY;
    CHECK(FreeDescriptorSets(a.handle,First,1,&Set)==a.result);check(true);
    CHECK(ResetDescriptorPool(a.handle,First,0)==a.result);check(true);
    a.result=VK_SUCCESS;
    CHECK(FreeDescriptorSets(a.handle,First,1,&Set)==VK_SUCCESS);check(false);CHECK(a.sets.count(Plain));
    allocate(&a,First);tag();
    CHECK(ResetDescriptorPool(a.handle,First,0)==VK_SUCCESS);check(false);CHECK(!a.sets.count(Plain));
    // The driver can hand the same raw value to a different pool before returning to the layer.
    for(bool reset:{false,true}){
        allocate(&a,First);tag();
        a.reuse=[&]{allocate(&a,Second);check(false);tag();};
        CHECK((reset?ResetDescriptorPool(a.handle,First,0):FreeDescriptorSets(a.handle,First,1,&Set))==VK_SUCCESS);
        a.reuse={};check(true);
        DestroyDescriptorPool(a.handle,Second,nullptr);check(false);
    }
    CHECK(a.destroyed==2);
    allocate(&a,First,2);tag();write(&a,Plain,Other);
}
// The upload and its consumers deliberately use different pools. The fake
// submit can retire a recording or image before returning to the layer.
void recordBase(Device* d,VkCommandBuffer cb,VkBuffer source=Pixels){
    VkBufferImageCopy copy{};
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent={32,32,1};
    blobUpload(d,cb,source,Image,1,&copy);
}
template<class Submit> void send(Device* d,const Submit& info,VkResult result){
    unsigned forwards=0;
    CHECK(blobSubmit(d,1,&info,[&]{
        ++forwards;
        if(d->reuse)d->reuse();
        return result;
    })==result&&forwards==1);
}
void uploadLifetime(){
    Device d(103);
    const auto x=reinterpret_cast<VkCommandBuffer>(21),y=reinterpret_cast<VkCommandBuffer>(22),z=reinterpret_cast<VkCommandBuffer>(23);
    init(&d,x);
    blobAllocateLocked(&d,Pool+1,y);
    blobAllocateLocked(&d,Pool+2,z);
    VkSubmitInfo first{VK_STRUCTURE_TYPE_SUBMIT_INFO};first.commandBufferCount=1;first.pCommandBuffers=&y;
    VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};command.commandBuffer=y;
    VkSubmitInfo2 second{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};second.commandBufferInfoCount=1;second.pCommandBufferInfos=&command;
    // A committed decal survives a discarded ordinary upload. Inside that
    // recording it is already unsafe to filter the draw.
    recordBase(&d,y,99);bindDraw(&d,y);
    CHECK(fades(&d,x));CHECK(native(&d,y));
    blobResetLocked(&d,y);CHECK(fades(&d,x));
    recordBase(&d,y,99);send(&d,first,VK_SUCCESS);
    CHECK(native(&d,x));
    for(unsigned action=0;action<4;++action){
        blobResetLocked(&d,y);recordBase(&d,y);
        CHECK(native(&d,x));
        if(action==0)blobResetLocked(&d,y);
        if(action==1)blobPoolLocked(&d,Pool+1,false);
        if(action==2){blobFreeLocked(&d,1,&y);blobAllocateLocked(&d,Pool+1,y);}
        if(action==3){blobPoolLocked(&d,Pool+1,true);blobAllocateLocked(&d,Pool+1,y);}
        send(&d,first,VK_SUCCESS);
        CHECK(native(&d,x));
    }
    recordBase(&d,y);
    send(&d,second,VK_ERROR_OUT_OF_HOST_MEMORY);CHECK(native(&d,x));
    d.reuse=[&]{blobResetLocked(&d,y);recordBase(&d,y,99);};
    send(&d,second,VK_SUCCESS);d.reuse={};
    CHECK(fades(&d,x));
    send(&d,first,VK_SUCCESS);CHECK(native(&d,x));
    blobResetLocked(&d,y);
    // Inspect a mapped upload at submission. Replaying a recording after a
    // staging write must not reapply the previous verdict.
    recordBase(&d,y);pixelsReadable=false;
    send(&d,first,VK_SUCCESS);CHECK(native(&d,x));
    pixelsReadable=true;
    send(&d,second,VK_SUCCESS);CHECK(fades(&d,x));
    for(unsigned kind=0;kind<7;++kind){
        for(unsigned mip:{1u,0u}){
            blobResetLocked(&d,z);blobResetLocked(&d,y);
            if(kind==0){VkImageCopy r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==1){VkImageBlit r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==2){VkImageResolve r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==3){VkImageSubresourceRange r{};r.baseMipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==4){VkImageCopy2 r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==5){VkImageBlit2 r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            if(kind==6){VkImageResolve2 r{};r.dstSubresource.mipLevel=mip;blobOverwrite(&d,z,Image,1,&r);}
            blobExecuteCommands(&d,y,1,&z);
            send(&d,first,VK_SUCCESS);CHECK(mip?fades(&d,x):native(&d,x));
        }
        recordBase(&d,y);send(&d,second,VK_SUCCESS);CHECK(fades(&d,x));
    }
    // A secondary is merged in order, and a later submit cannot be undone
    // by an older, slower call returning to the layer.
    blobResetLocked(&d,y);
    recordBase(&d,y);blobExecuteCommands(&d,y,1,&z);
    send(&d,first,VK_SUCCESS);CHECK(native(&d,x));
    blobResetLocked(&d,z);recordBase(&d,z);
    blobExecuteCommands(&d,y,1,&z);
    d.reuse=[&]{
        blobResetLocked(&d,z);recordBase(&d,z,99);
        VkSubmitInfo other=first;other.pCommandBuffers=&z;
        CHECK(blobSubmit(&d,1,&other,[]{return VK_SUCCESS;})==VK_SUCCESS);
    };
    send(&d,first,VK_SUCCESS);d.reuse={};CHECK(native(&d,x));
    d.reuse=[&]{
        blobImageGoneLocked(&d,Image);
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType=VK_IMAGE_TYPE_2D;image.extent={32,32,1};image.format=VK_FORMAT_R8G8B8A8_UNORM;
        image.arrayLayers=1;image.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
        blobImageCreated(&d,Image,image);write(&d,Set,Decal);
    };
    send(&d,second,VK_SUCCESS);d.reuse={};CHECK(native(&d,x));
    blobPoolLocked(&d,Pool,true);blobPoolLocked(&d,Pool+1,true);blobPoolLocked(&d,Pool+2,true);
    blobShadowFree(&d);
}

void observerAllocationFailures(){
    // Exercise every allocation made while registering two sets, including
    // the case where another pool is still releasing the raw handles.
    for(unsigned fail=1;fail<=12;++fail){
        Device d(201);
        allocate(&d,First,2);
        d.sets[Set]={};d.sets[Plain]={};
        failAllocation=fail;
        try{allocate(&d,Second,2);}catch(const std::bad_alloc&){CHECK(false);failAllocation=0;continue;}
        failAllocation=0;
        CHECK(d.sets.empty());
        auto& registry=d.descriptorSets;
        size_t members=0;
        for(auto& p:registry.pools){
            for(auto set:p.second){
                const auto owner=registry.owners.find(set);
                CHECK(owner!=registry.owners.end()&&owner->second.pool==p.first&&owner->second.index<p.second.size()&&p.second[owner->second.index]==set);
                ++members;
            }
        }
        CHECK(members==registry.owners.size());
        d.sets[Set]={};d.sets[Plain]={};
        CHECK(ResetDescriptorPool(d.handle,Second,0)==VK_SUCCESS);
        allocate(&d,First,2);
        CHECK(d.sets.empty()&&registry.owners.size()==2);
    }
    for(unsigned fail=1;fail<=8;++fail){
        Device d(202);
        d.blobShadow.tracking=true;d.skyTextures.images.insert(Image);
        failAllocation=fail;
        try{write(&d,Set,Decal);}catch(const std::bad_alloc&){CHECK(false);failAllocation=0;continue;}
        failAllocation=0;
        for(const auto& item:d.blobShadow.identities)CHECK(item.second&&*item.second==Image);
        blobImageGoneLocked(&d,Image);
    }
}

namespace shadowSettings {
std::mutex dispatchLock;
std::unordered_map<unsigned,Device*> devices;
std::wstring layerDir;
nlvk::AoSettings localAoSettings;
std::atomic<bool> menuBackdropWanted{};
bool menuEffectsWanted(const nlvk::AoSettings&){return false;}
namespace receivermarks {std::atomic<bool> wanted{};}
constexpr int markerMode=3;
bool enabled=true;
void applyLayerSettings(nlvk::AoSettings&){layerEffectsOn=enabled;}
void readAoIni(const std::wstring&,nlvk::AoSettings&){}
void readAoSettings(nlvk::AoSettings&){}
void layerDiagApply(nlvk::AoSettings&){}
#include "shadow_settings.inc"

void exercise(){
    rebuildAoSettings(); // loader startup before device creation
    Device a(201),b(202);
    devices={{1,&a},{2,&b}};
    auto& first=a.host.temporal.shadows;
    auto& second=b.host.temporal.shadows;
    const auto request=[](Device& d){return beginShadowHandoff(&d,aoSettings,false,true);};
    const auto stock=[](const auto& gate){return !gate.hideTerrain()&&gate.blob()==nlvk::ShadowHandoff::Native;};
    first.publish(request(a));
    auto pending=request(b);
    localAoSettings.weather=true;
    rebuildAoSettings(); // unrelated change must preserve accepted and pending coverage
    second.publish(pending);
    CHECK(first.hideTerrain()&&second.hideTerrain()&&second.blob()==40);
    pending=request(b);
    enabled=false;
    rebuildAoSettings();
    CHECK(stock(first)); // before the next world recording
    enabled=true;
    rebuildAoSettings();
    second.publish(pending); // old submission returns after off -> on
    CHECK(stock(second));
    first.publish(request(a));
    localAoSettings.provider=false;localAoSettings.actorShadows=false;localAoSettings.staticShadows=0;
    rebuildAoSettings();
    CHECK(stock(first));
    localAoSettings.provider=true;localAoSettings.shadow.blobShadows=false;
    rebuildAoSettings(); // standalone user choices need no directional replacement
    CHECK(first.hideTerrain()&&first.blob()==0&&second.hideTerrain()&&second.blob()==0);
    Device fresh(203);
    initShadowHandoff(&fresh);
    CHECK(fresh.host.temporal.shadows.hideTerrain()&&fresh.host.temporal.shadows.blob()==0);
    enabled=false;
    rebuildAoSettings();
    CHECK(stock(first)&&stock(second));
    devices.clear();
    enabled=true;localAoSettings={};rebuildAoSettings();
}
}

int main(){
    shadowSettings::exercise();
    uploadLifetime();observerAllocationFailures();
    Device a(101),b(102);
    const auto x=reinterpret_cast<VkCommandBuffer>(1),y=reinterpret_cast<VkCommandBuffer>(2);
    const auto z=reinterpret_cast<VkCommandBuffer>(3);
    // The application can create templates before the first image or shader starts tracking.
    VkDescriptorUpdateTemplateEntry entry{0,0,1,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,0,sizeof(VkDescriptorImageInfo)};
    VkDescriptorUpdateTemplateCreateInfo t{VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO};
    t.descriptorUpdateEntryCount=1;t.pDescriptorUpdateEntries=&entry;
    blobTemplateCreated(&a,43,t);
    init(&a,x);CHECK(fades(&a,x));
    const VkDescriptorImageInfo ordinary{0,Other,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    blobTemplateUpdate(&a,Set,43,&ordinary);CHECK(native(&a,x));
    blobTemplateGone(&a,43);write(&a,Set,Decal);CHECK(fades(&a,x));
    init(&b,y);CHECK(fades(&b,y));
    // All non-dispatchable inputs match. The derived pipeline and frame controls are device-local.
    bindDraw(&a,x);CHECK(fades(&a,x));
    auto& gate=b.host.temporal.shadows;
    auto pending=beginShadowHandoff(&b,aoSettings,false,true);
    CHECK(!gate.hideTerrain());
    CHECK(fades(&a,x));bindDraw(&b,y);CHECK(native(&b,y));
    gate.publish(pending);
    CHECK(gate.hideTerrain());
    CHECK(fades(&b,y));
    auto changed=aoSettings;changed.shadow.blobStrength=65;
    gate.publish(beginShadowHandoff(&b,changed,false,true));CHECK(native(&b,y));
    changed.shadow.blobShadows=false;
    beginShadowHandoff(&b,changed,true,true);
    CHECK(gate.hideTerrain()&&blobDraw(&b,y,0,3).skip);
    layerEffectsOn=false;
    gate.publish(beginShadowHandoff(&b,changed,true,true));
    CHECK(!gate.hideTerrain()&&native(&b,y));
    layerEffectsOn=true;
    gate.publish(beginShadowHandoff(&b,aoSettings,false,true));CHECK(fades(&b,y));
    descriptorLifetime(a,b,x,y);
    recordReplacement(a,x);

    // One raw template ID, two input offsets. Keep both reads in bounds even on a broken implementation.
    blobTemplateCreated(&a,44,t);entry.offset=entry.stride;blobTemplateCreated(&b,44,t);
    VkDescriptorImageInfo data[2]={{0,Decal,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},{0,Other,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    blobTemplateUpdate(&a,Set,44,data);blobTemplateUpdate(&b,Set,44,data);
    bindDraw(&b,y);CHECK(native(&b,y));bindDraw(&a,x);CHECK(fades(&a,x));
    blobTemplateGone(&b,44);
    write(&a,Set,Other);blobTemplateUpdate(&a,Set,44,data);CHECK(fades(&a,x));
    blobTemplateGone(&a,44);
    blobPipelineGone(&b,Original);CHECK(b.released==1);
    blobShadowFree(&b);CHECK(b.released==1);
    CHECK(fades(&a,x));

    // Recreate the first pipeline before testing recording lifetime independently of device collisions.
    blobPipelineGone(&a,Original);blobPipelineGone(&a,Missing);
    CHECK(a.released==1);
    makePipeline(&a);write(&a,Set,Decal);bindDraw(&a,x);CHECK(fades(&a,x));
    blobBindPipeline(&a,x,Missing);CHECK(native(&a,x));

    // Alternate recording order and ownership without mutating a command buffer concurrently.
    {std::lock_guard<std::mutex> g(objectLock);blobAllocateLocked(&a,Pool+1,z);}
    bindDraw(&a,x);bindDraw(&a,z,Plain);CHECK(native(&a,z));CHECK(fades(&a,x));
    std::thread([&]{CHECK(fades(&a,x));}).join();
    bindDraw(&a,z);bindDraw(&a,x);
    {std::lock_guard<std::mutex> g(objectLock);blobResetLocked(&a,x);}
    blobBindPipeline(&a,x,Original);CHECK(native(&a,x));CHECK(fades(&a,z));
    bindDraw(&a,x);
    {std::lock_guard<std::mutex> g(objectLock);blobPoolLocked(&a,Pool,false);}
    CHECK(native(&a,x));CHECK(fades(&a,z));
    bindDraw(&a,x);
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto sibling=reinterpret_cast<VkCommandBuffer>(4);
        blobAllocateLocked(&a,Pool,sibling);
        const VkCommandBuffer batch[]={x,sibling};
        const auto before=deviceEpoch.load();
        blobFreeLocked(&a,2,batch);CHECK(deviceEpoch.load()==before+1);
        blobAllocateLocked(&a,Pool,x);
    }
    CHECK(native(&a,x));
    bindDraw(&a,x);
    {std::lock_guard<std::mutex> g(objectLock);blobPoolLocked(&a,Pool,true);blobAllocateLocked(&a,Pool,x);}
    CHECK(native(&a,x));CHECK(fades(&a,z));

    bindDraw(&a,x);CHECK(fades(&a,x));
    blobExecuteCommands(&a,x,1,&z);blobBindPipeline(&a,x,Original);
    CHECK(native(&a,x));CHECK(fades(&a,z));
    bindDraw(&a,x);
    t.templateType=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR;
    t.pipelineBindPoint=VK_PIPELINE_BIND_POINT_COMPUTE;
    blobTemplateCreated(&a,44,t);
    CHECK(!blobPushOther(&a,x,0,44));CHECK(fades(&a,x));
    blobTemplateGone(&a,44);
    CHECK(blobPushOther(&a,x,0,44));CHECK(native(&a,x));
    t.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    blobTemplateCreated(&a,44,t);
    write(&a,0,Decal,x);CHECK(fades(&a,x));
    CHECK(blobPushOther(&a,x,0,44));CHECK(native(&a,x));
    blobTemplateGone(&a,44);
    bindDraw(&a,x);blobPush(&a,x,0,1,nullptr);CHECK(native(&a,x));
    bindDraw(&a,x);
    write(&a,0,Other,x);CHECK(native(&a,x));
    write(&a,0,Decal,x);CHECK(fades(&a,x));
    blobBindSets(&a,x,0,1,&Plain);CHECK(native(&a,x));
    bindDraw(&a,x);
    upload(&a,1,16);CHECK(fades(&a,x));
    upload(&a,0,16);CHECK(native(&a,x));
    upload(&a);CHECK(fades(&a,x));
    upload(&a,0,32,99);CHECK(native(&a,x));
    upload(&a);CHECK(fades(&a,x));
    write(&a,0,Decal,z);CHECK(fades(&a,z));
    {std::lock_guard<std::mutex> g(objectLock);blobImageGoneLocked(&a,Image);}
    CHECK(native(&a,x));CHECK(native(&a,z));
    makeImage(&a);CHECK(native(&a,x));CHECK(native(&a,z));
    write(&a,Set,Decal);CHECK(fades(&a,x));
    {std::lock_guard<std::mutex> g(objectLock);blobSetGoneLocked(&a,Set);}
    bindDraw(&a,x);CHECK(native(&a,x));
    write(&a,Set,Decal);CHECK(fades(&a,x));
    blobShadowFree(&a);CHECK(a.released==2);
    return failures?1:0;
}
