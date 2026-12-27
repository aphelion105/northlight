// Blob decal filter (plan step 13): D3D9's BlobShadows / BlobShadowStrength on the client's round decal. Included
// after bufferBytes; the hooks that call it are declared near actor_shadow_device.inl. Everything is gated by the
// Shadows family, so nothing is tracked, rewritten or hidden with it off.
//
// How the decal is found (decisions log, task 7.1): it arrives as a 32x32 block-compressed image, is reached by a
// bindless index (set 2 binding 0 slot, held in the draw's per-draw record at +128), and is recognised by content:
// the upload is decoded to RGBA and compared with NorthlightShadowBlobModel's reference. Hidden at strength 0 (or on a
// pipeline that is not a modulate blend); faded by a fragment variant of the pipeline for strength 1..99.
// Which tagged images does a draw sample? Shared by the blob decal and the weather textures (weather_textures.inl): both
// keep (binding<<32|element) -> image per descriptor set, and a draw's images come from the sets it binds or from the
// bindless slots its per-draw record names.
using PlacedImages=std::unordered_map<VkDescriptorSet,std::unordered_map<uint64_t,VkImage>>;
using PushedImages=std::unordered_map<uint64_t,VkImage>;
inline uint64_t placedKey(uint32_t binding,uint32_t element){return uint64_t(binding)<<32|element;}
// Does a set the draw binds hold a tagged image? Every bound set except the bindless array (2) counts: that one holds every
// bindless texture. Lock held.
template<class Tagged> bool boundSetHit(const PlacedImages& placed,const VkDescriptorSet (&sets)[8],const PushedImages (&pushed)[8],Tagged&& tagged,unsigned& index){
    for(unsigned i=0;i<8;++i){
        if(i==2)continue;
        bool hit=false;
        if(sets[i]){
            const auto set=placed.find(sets[i]);
            if(set!=placed.end())for(const auto& entry:set->second)if(tagged(entry.second))hit=true;
        }
        for(const auto& entry:pushed[i])if(tagged(entry.second))hit=true;
        if(hit){index=i;return true;}
    }
    return false;
}
// Does the per-draw record at `firstInstance` (set 3 binding 0, bindless set 2) name a tagged image? Lock held.
template<class Tagged> bool recordHit(Device* dev,const PlacedImages& placed,const VkDescriptorSet (&sets)[8],uint32_t firstInstance,Tagged&& tagged){
    if(!sets[2]||!sets[3])return false;
    const auto set=dev->sets.find(sets[3]);
    const auto slots=placed.find(sets[2]);
    if(set==dev->sets.end()||slots==placed.end())return false;
    for(const auto& binding:set->second){
        if(binding.binding)continue;
        const VkDeviceSize at=VkDeviceSize(firstInstance)*160+128;
        const unsigned char* bytes=at>binding.range||16>binding.range-at?nullptr:bufferBytes(dev,binding.buffer,binding.offset+at,16);
        if(!bytes)return false;
        uint32_t indices[4];std::memcpy(indices,bytes,16);
        // Each component packs two 16-bit slots (the stock shaders read `& 65535u` and `>> 16`).
        for(const uint32_t packed:indices)for(const uint32_t index:{packed&65535u,packed>>16}){
            const auto slot=slots->second.find(placedKey(0,index));
            if(slot!=slots->second.end()&&tagged(slot->second))return true;
        }
        return false;
    }
    return false;
}

namespace blobshadow {
struct Image {VkFormat format=VK_FORMAT_UNDEFINED;uint32_t mips=0;int verdict=-1;};   // verdict: -1 unknown, 0 no, 1 blob
struct Variant {Device* dev=nullptr;VkPipeline faint=VK_NULL_HANDLE;};
struct State {
    std::unordered_map<VkImage,Image> images;
    std::unordered_map<VkDescriptorSet,std::unordered_map<uint64_t,VkImage>> placed;   // (binding<<32|element) holding a 32x32 candidate image
    std::unordered_map<VkShaderModule,std::vector<uint32_t>> fragments;               // code of fragments the fade can rewrite
    std::unordered_set<VkPipeline> modulate;
    std::unordered_map<VkPipeline,Variant> variants;
    std::unordered_map<VkDescriptorUpdateTemplate,std::vector<VkDescriptorUpdateTemplateEntry>> templates;   // set-update templates
    std::unordered_set<VkImageView> decalViews;   // views of the decal image, however they are bound
    unsigned blobImages=0,logged=0,inlineLogged=0;
};
inline State& state(){static State s;return s;}
inline uint64_t key(uint32_t binding,uint32_t element){return placedKey(binding,element);}
struct Bind {
    VkCommandBuffer cb=VK_NULL_HANDLE;VkPipeline pipeline=VK_NULL_HANDLE;
    VkDescriptorSet sets[8]{};   // the sets bound at each index; 2 is the bindless array, 3 the per-draw buffers
    std::unordered_map<uint64_t,VkImage> pushed[8];   // candidate images pushed to each set index
};
inline Bind& bind(){static thread_local Bind b;return b;}
std::atomic<bool> tracking{false};      // Shadows family on
std::atomic<bool> filtering{false};     // the filter acts this frame (D3D9's blobFilterActive)
std::atomic<unsigned> strength{100};    // BlobShadows ? BlobShadowStrength : 0
std::atomic<bool> terrainShadowLast{false};   // last frame's Northlight terrain shadow with ActorShadows on
std::atomic<unsigned> skipped{0},faded{0},seen{0},pushOther{0};
}

// CreateImage hook; the caller holds no lock.
void blobImageCreated(VkImage image,const VkImageCreateInfo& info){
    if(!blobshadow::tracking.load(std::memory_order_relaxed)&&!shadowsFamilyOn()&&!screenWeatherFamilyOn()&&!skyFamilyOn()&&!tideglassFamilyOn())return;
    blobshadow::tracking.store(true,std::memory_order_relaxed);
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    s.images.erase(image);
    if(shadowsFamilyOn()&&info.imageType==VK_IMAGE_TYPE_2D&&info.extent.width==32&&info.extent.height==32&&info.arrayLayers==1&&
       (info.usage&VK_IMAGE_USAGE_SAMPLED_BIT)&&nlvk::blob::isCandidateFormat(unsigned(info.format)))
        s.images[image]={info.format,info.mipLevels,-1};
}

// CmdCopyBufferToImage hook: the content check of level 0.
void blobUpload(Device* dev,VkBuffer source,VkImage image,uint32_t count,const VkBufferImageCopy* regions){
    if(!blobshadow::tracking.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    const auto found=s.images.find(image);
    if(found==s.images.end())return;
    for(uint32_t i=0;i<count;++i){
        const auto& r=regions[i];
        if(r.imageSubresource.mipLevel||r.imageExtent.width!=32||r.imageExtent.height!=32||r.imageOffset.x||r.imageOffset.y)continue;
        const size_t need=nlvk::blob::levelBytes(unsigned(found->second.format));
        const unsigned char* bytes=r.bufferRowLength&&r.bufferRowLength!=32?nullptr:bufferBytes(dev,source,r.bufferOffset,need);
        if(!bytes){
            if(s.logged++<40)logf("BLOBSHADOW upload unreadable image=%llx format=%d rowLength=%u",hid(image),int(found->second.format),r.bufferRowLength);
            continue;
        }
        const bool blob=nlvk::blob::isBlob(unsigned(found->second.format),bytes,need);
        if(blob&&found->second.verdict!=1)++s.blobImages;
        if(!blob&&found->second.verdict==1&&s.blobImages)--s.blobImages;
        found->second.verdict=blob;
        if(blob){
            unsigned views=0;
            for(const auto& v:dev->views)if(v.second.image==image){++views;s.decalViews.insert(v.first);}
            logf("BLOBSHADOW decal image=%llx format=%d views=%u",hid(image),int(found->second.format),views);
        }
    }
}

// UpdateDescriptorSets hook; the caller holds no lock. Tracks which (binding, element) of each set holds a candidate image.
// Records, or clears, the candidate image behind `imageView` at (set, key). Lock held.
// The descriptor tracker also keeps the images the weather tags may name (weather_textures.inl).
bool blobTracked(Device* dev,const blobshadow::State& s,VkImage image){return s.images.count(image)||dev->weatherLens.textures.images.count(image)||dev->skyTextures.images.count(image)||dev->liquidTextures.images.count(image);}
void blobPlace(Device* dev,blobshadow::State& s,VkDescriptorSet set,uint64_t key,VkImageView imageView,unsigned type){
    const auto view=dev->views.find(imageView);
    if(view!=dev->views.end()){
        const auto image=s.images.find(view->second.image);
        if(image!=s.images.end()&&image->second.verdict==1)s.decalViews.insert(imageView);
    }
    if(type!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)return;
    if(view!=dev->views.end()&&blobTracked(dev,s,view->second.image))s.placed[set][key]=view->second.image;
    else if(const auto found=s.placed.find(set);found!=s.placed.end())found->second.erase(key);
}
void blobDescriptors(Device* dev,uint32_t count,const VkWriteDescriptorSet* writes,uint32_t copies,const VkCopyDescriptorSet* sources){
    if(!blobshadow::tracking.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    for(uint32_t n=0;n<count;++n){
        const auto& w=writes[n];
        if(!w.pImageInfo||(w.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE&&
                           w.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE&&w.descriptorType!=VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT))continue;
        for(uint32_t i=0;i<w.descriptorCount;++i){
            blobPlace(dev,s,w.dstSet,blobshadow::key(w.dstBinding,w.dstArrayElement+i),w.pImageInfo[i].imageView,unsigned(w.descriptorType));
        }
    }
    for(uint32_t n=0;n<copies;++n){
        const auto& c=sources[n];
        for(uint32_t i=0;i<c.descriptorCount;++i){
            const auto from=blobshadow::key(c.srcBinding,c.srcArrayElement+i),to=blobshadow::key(c.dstBinding,c.dstArrayElement+i);
            VkImage image=VK_NULL_HANDLE;
            if(const auto source=s.placed.find(c.srcSet);source!=s.placed.end()){
                const auto at=source->second.find(from);
                if(at!=source->second.end())image=at->second;
            }
            if(image)s.placed[c.dstSet][to]=image;
            else if(const auto set=s.placed.find(c.dstSet);set!=s.placed.end())set->second.erase(to);
        }
    }
}

// Descriptor update templates: the client may write its textures through them. The caller holds no lock.
void blobTemplateCreated(VkDescriptorUpdateTemplate handle,const VkDescriptorUpdateTemplateCreateInfo& info){
    if(!blobshadow::tracking.load(std::memory_order_relaxed)||info.templateType!=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET)return;
    std::lock_guard<std::mutex> g(objectLock);
    blobshadow::state().templates[handle].assign(info.pDescriptorUpdateEntries,info.pDescriptorUpdateEntries+info.descriptorUpdateEntryCount);
}
void blobPushOther(){blobshadow::pushOther.fetch_add(1,std::memory_order_relaxed);}
void blobTemplateGone(VkDescriptorUpdateTemplate handle){
    std::lock_guard<std::mutex> g(objectLock);
    blobshadow::state().templates.erase(handle);
}
void blobTemplateUpdate(Device* dev,VkDescriptorSet set,VkDescriptorUpdateTemplate handle,const void* data){
    if(!blobshadow::tracking.load(std::memory_order_relaxed)||!data)return;
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    const auto found=s.templates.find(handle);
    if(found==s.templates.end())return;
    for(const auto& entry:found->second){
        if(entry.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&entry.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE&&
           entry.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)continue;
        for(uint32_t i=0;i<entry.descriptorCount;++i){
            VkDescriptorImageInfo info;
            std::memcpy(&info,static_cast<const char*>(data)+entry.offset+size_t(i)*entry.stride,sizeof info);
            blobPlace(dev,s,set,blobshadow::key(entry.dstBinding,entry.dstArrayElement+i),info.imageView,unsigned(entry.descriptorType));
        }
    }
}

// CreateShaderModule hook: keeps the code of fragments the fade can rewrite. The caller holds no lock.
void blobModule(Device*,const VkShaderModuleCreateInfo* info,VkShaderModule module){
    if(shadowsFamilyOn()||screenWeatherFamilyOn()||skyFamilyOn()||tideglassFamilyOn())blobshadow::tracking.store(true,std::memory_order_relaxed);   // weather, sky & liquid tags need the bind and descriptor tracking too
    if(!shadowsFamilyOn())return;
    const nlvk::actor_spirv::Module code(info->pCode,info->codeSize/sizeof(uint32_t));
    if(!code.valid||!code.entry(4))return;   // fade() judges the shape when a modulate pipeline is built
    std::lock_guard<std::mutex> g(objectLock);
    blobshadow::state().fragments[module].assign(info->pCode,info->pCode+info->codeSize/sizeof(uint32_t));
}
void blobModuleGone(VkShaderModule module){
    std::lock_guard<std::mutex> g(objectLock);
    blobshadow::state().fragments.erase(module);
}

// CreateGraphicsPipelines hook: notes modulate-blend pipelines and, when a fade is wanted, builds the faint twin.
void blobPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    if(!blobshadow::tracking.load(std::memory_order_relaxed)||!info.pColorBlendState||!info.pColorBlendState->attachmentCount||
       !info.pColorBlendState->pAttachments||!info.pStages)return;
    const auto& a=info.pColorBlendState->pAttachments[0];
    if(!nlvk::blob::modulateBlend(a.blendEnable!=0,unsigned(a.colorBlendOp),unsigned(a.srcColorBlendFactor),unsigned(a.dstColorBlendFactor)))return;
    unsigned wanted;
    {std::lock_guard<std::mutex> g(aoLock);wanted=nlvk::blob::effectiveStrength(aoSettings.shadow.blobShadows,aoSettings.shadow.blobStrength);}
    std::vector<uint32_t> faint;
    uint32_t index=~0u;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto& s=blobshadow::state();
        s.modulate.insert(original);
        if(wanted==0||wanted>=100)return;
        for(uint32_t i=0;i<info.stageCount;++i){
            if(info.pStages[i].stage!=VK_SHADER_STAGE_FRAGMENT_BIT)continue;
            const auto code=s.fragments.find(info.pStages[i].module);
            if(code==s.fragments.end()){if(s.logged++<8)logf("BLOBSHADOW faint unavailable pipeline=%llx reason=no-code",hid(original));return;}
            const nlvk::actor_spirv::Module shader(code->second.data(),code->second.size());
            faint=nlvk::blob::fade(shader,wanted);
            if(faint.empty()&&s.logged++<8)logf("BLOBSHADOW faint unavailable pipeline=%llx reason=%s",hid(original),nlvk::blob::fadeWhy(shader));
            index=i;
        }
    }
    if(faint.empty()||index==~0u)return;
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.codeSize=faint.size()*sizeof(uint32_t);module.pCode=faint.data();
    VkShaderModule shader=VK_NULL_HANDLE;
    if(dev->CreateShaderModule(dev->handle,&module,nullptr,&shader)!=VK_SUCCESS)return;
    std::vector<VkPipelineShaderStageCreateInfo> stages(info.pStages,info.pStages+info.stageCount);
    stages[index].module=shader;
    auto create=info;
    create.pStages=stages.data();
    create.flags&=~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);
    create.basePipelineHandle=VK_NULL_HANDLE;create.basePipelineIndex=-1;
    VkPipeline variant=VK_NULL_HANDLE;
    const VkResult result=dev->createNorthlightPipeline(create,&variant);
    dev->DestroyShaderModule(dev->handle,shader,nullptr);
    if(result!=VK_SUCCESS||!variant){if(variant)dev->DestroyPipeline(dev->handle,variant,nullptr);return;}
    {std::lock_guard<std::mutex> g(objectLock);blobshadow::state().variants[original]={dev,variant};}
    logf("BLOBSHADOW faint pipeline=%llx strength=%u",hid(original),wanted);
}
void blobPipelineGone(Device* dev,VkPipeline pipeline){
    VkPipeline variant=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto& s=blobshadow::state();
        s.modulate.erase(pipeline);
        const auto found=s.variants.find(pipeline);
        if(found==s.variants.end()||found->second.dev!=dev)return;
        variant=found->second.faint;s.variants.erase(found);
    }
    dev->DestroyPipeline(dev->handle,variant,nullptr);
}
void blobShadowFree(Device* dev){
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    for(auto it=s.variants.begin();it!=s.variants.end();){
        if(it->second.dev==dev){dev->DestroyPipeline(dev->handle,it->second.faint,nullptr);it=s.variants.erase(it);}
        else ++it;
    }
}

// Command-recording hooks: the bound pipeline and sets of this thread's command buffer.
void blobBindPipeline(VkCommandBuffer cb,VkPipeline pipeline){
    if(!blobshadow::tracking.load(std::memory_order_relaxed))return;
    auto& b=blobshadow::bind();
    if(b.cb!=cb){b=blobshadow::Bind{};b.cb=cb;}
    b.pipeline=pipeline;
}
void blobBindSets(VkCommandBuffer cb,uint32_t first,uint32_t count,const VkDescriptorSet* list){
    if(!blobshadow::tracking.load(std::memory_order_relaxed))return;
    auto& b=blobshadow::bind();
    if(b.cb!=cb){b=blobshadow::Bind{};b.cb=cb;}
    for(uint32_t i=0;i<8;++i)if(first<=i&&i<first+count)b.sets[i]=list[i-first];
}
// CmdPushDescriptorSetKHR hook: pushed candidate images of set 0 and 1 live with the command buffer, not a set.
void blobPush(Device* dev,VkCommandBuffer cb,uint32_t set,uint32_t count,const VkWriteDescriptorSet* writes){
    if(!blobshadow::tracking.load(std::memory_order_relaxed)||set>=8)return;
    auto& b=blobshadow::bind();
    if(b.cb!=cb){b=blobshadow::Bind{};b.cb=cb;}
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    for(uint32_t n=0;n<count;++n){
        const auto& w=writes[n];
        if((w.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)||!w.pImageInfo)continue;
        for(uint32_t i=0;i<w.descriptorCount;++i){
            const auto key=blobshadow::key(w.dstBinding,w.dstArrayElement+i);
            const auto view=dev->views.find(w.pImageInfo[i].imageView);
            if(view!=dev->views.end()&&blobTracked(dev,s,view->second.image))b.pushed[set][key]=view->second.image;
            else b.pushed[set].erase(key);
        }
    }
}

// Does the draw sample the decal through a set of its own (the stock inline path: the textures are written to a small set just
// before the draw, the per-draw record unused)? Every bound set except the bindless array counts. Lock held.
bool blobInlineDecal(blobshadow::State& s,const blobshadow::Bind& b,unsigned& index){
    return boundSetHit(s.placed,b.sets,b.pushed,[&](VkImage image){
        const auto found=s.images.find(image);
        return found!=s.images.end()&&found->second.verdict==1;
    },index);
}

// A draw that samples the decal through a set of its own, and is a modulate blend like D3D9's decal. Other draws can share such a
// set (a ring of small sets is rewritten per draw), so a hit that is not a modulate blend is only logged: the first few, with the
// draw's shape, to say what the decal's draw looks like. Lock held.
bool blobInlineHit(blobshadow::State& s,const blobshadow::Bind& b,uint32_t count,uint32_t firstInstance,const char* kind){
    unsigned index=0;
    if(!blobInlineDecal(s,b,index))return false;
    const bool modulate=s.modulate.count(b.pipeline)!=0;
    if(s.inlineLogged++<12)
        logf("BLOBSHADOW inline hit set=%u pipeline=%llx modulate=%d count=%u firstInstance=%u kind=%s",index,hid(b.pipeline),modulate?1:0,count,firstInstance,kind);
    return modulate;
}

// Does the per-draw record at `firstInstance` (set 3 binding 0, bindless set 2) name the decal? Lock held.
bool blobRecordDecal(Device* dev,blobshadow::State& s,const blobshadow::Bind& b,uint32_t firstInstance){
    return recordHit(dev,s.placed,b.sets,firstInstance,[&](VkImage image){
        const auto found=s.images.find(image);
        return found!=s.images.end()&&found->second.verdict==1;
    });
}

// The action for a draw known to sample the decal. Lock held.
BlobDraw blobDecide(blobshadow::State& s,const blobshadow::Bind& b){
    BlobDraw result;
    const bool modulate=s.modulate.count(b.pipeline)!=0;
    VkPipeline faint=VK_NULL_HANDLE;
    const auto variant=s.variants.find(b.pipeline);
    if(variant!=s.variants.end())faint=variant->second.faint;
    blobshadow::seen.fetch_add(1,std::memory_order_relaxed);
    switch(nlvk::blob::action(blobshadow::strength.load(std::memory_order_relaxed),modulate,true)){
        case nlvk::blob::Action::Skip:result.skip=true;blobshadow::skipped.fetch_add(1,std::memory_order_relaxed);break;
        case nlvk::blob::Action::Faint:
            // Without a faint twin (strength changed since the pipeline was made) the decal stays as drawn.
            if(faint){result.faint=faint;result.original=b.pipeline;blobshadow::faded.fetch_add(1,std::memory_order_relaxed);}
            break;
        case nlvk::blob::Action::Draw:break;
    }
    return result;
}

// What to do with a direct draw whose per-draw record starts at `firstInstance`.
BlobDraw blobDraw(Device* dev,VkCommandBuffer cb,uint32_t firstInstance,uint32_t count){
    if(!blobshadow::filtering.load(std::memory_order_relaxed))return {};
    const auto& b=blobshadow::bind();
    if(b.cb!=cb||!b.pipeline)return {};
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    if(!s.blobImages)return {};
    if(!blobInlineHit(s,b,count,firstInstance,"draw")&&!blobRecordDecal(dev,s,b,firstInstance))return {};
    return blobDecide(s,b);
}

// An indirect draw. When the decal is bound through set 0 or 1 every command of the call samples it, so the whole call is
// hidden or faded; a decal named only by a per-draw record would need the call split, so those are only counted (log).
BlobDraw blobIndirect(Device* dev,VkCommandBuffer cb,bool indexed,VkBuffer buffer,VkDeviceSize offset,uint32_t count,uint32_t stride,
                      VkBuffer countBuffer,VkDeviceSize countOffset){
    if(!blobshadow::filtering.load(std::memory_order_relaxed))return {};
    const auto& b=blobshadow::bind();
    if(b.cb!=cb||!b.pipeline)return {};
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=blobshadow::state();
    if(!s.blobImages)return {};
    if(blobInlineHit(s,b,count,0,"indirect"))return blobDecide(s,b);
    uint32_t n=count;
    if(countBuffer){
        const unsigned char* c=bufferBytes(dev,countBuffer,countOffset,4);
        if(!c)return {};
        uint32_t written;std::memcpy(&written,c,4);n=std::min(n,written);
    }
    const uint32_t size=indexed?20u:16u;
    if(!stride)stride=size;
    for(uint32_t i=0;i<n;++i){
        const unsigned char* cmd=bufferBytes(dev,buffer,offset+VkDeviceSize(i)*stride,size);
        if(!cmd)return {};
        uint32_t firstInstance;std::memcpy(&firstInstance,cmd+(indexed?16:12),4);
        blobRecordDecal(dev,s,b,firstInstance);   // a decal named only by a per-draw record cannot be split out of the call
    }
    return {};
}

// Once per world pass (drawWorldEffects, before this frame's decision): D3D9's effective strength and filter state,
// and the 600-present log.
void blobShadowUpdate(const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    const bool on=shadowsFamilyOn();
    const unsigned effective=nlvk::blob::effectiveStrength(s.shadow.blobShadows,s.shadow.blobStrength);
    bool terrainShadow=blobshadow::terrainShadowLast.load(std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* knob=std::getenv("NORTHLIGHT_TEST_BLOB_TERRAIN_SHADOW"))terrainShadow=*knob=='1';   // the fixture has no terrain shadow pass
    logf("BLOBSHADOW fixture family=%d blobShadows=%d actorShadows=%d terrain=%d effective=%u",on?1:0,s.shadow.blobShadows?1:0,s.actorShadows?1:0,terrainShadow?1:0,effective);
#endif
    const bool active=nlvk::blob::filterActive(on&&layerEffectsOn.load(std::memory_order_relaxed),s.shadow.blobShadows,terrainShadow,s.actorShadows);
    blobshadow::strength.store(effective,std::memory_order_relaxed);
    blobshadow::filtering.store(active,std::memory_order_relaxed);
    static unsigned frames=0;
    if(on&&++frames%600==0&&NorthlightDiagnostics::enabled()){
        unsigned images;
        {std::lock_guard<std::mutex> g(objectLock);images=blobshadow::state().blobImages;}
        const unsigned skipped=blobshadow::skipped.exchange(0),faded=blobshadow::faded.exchange(0),seen=blobshadow::seen.exchange(0),
                       pushOther=blobshadow::pushOther.exchange(0);
        logf("BLOBSHADOW images=%u action=%s strength=%u draws=%u hidden=%u faint=%u pushother=%u",images,
             active?(effective==0?"hide":effective<100?"faint":"keep"):"off",effective,seen,skipped,faded,pushOther);
    }
}
