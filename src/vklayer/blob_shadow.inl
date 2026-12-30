// Blob decal filter (plan step 13): D3D9's BlobShadows / BlobShadowStrength on the client's round decal. Included
// after bufferBytes. The tracking is also shared with weather, sky and liquid
// tags. The shadow family alone controls decal recognition and filtering.
//
// How the decal is found (decisions log, task 7.1): it arrives as a 32x32 block-compressed image, is reached by a
// bindless index (set 2 binding 0 slot, held in the draw's per-draw record at +128), and is recognised by content:
// the upload is decoded to RGBA and compared with NorthlightShadowBlobModel's reference. Hidden at strength 0 (or on a
// pipeline that is not a modulate blend); faded by a fragment variant of the pipeline for strength 1..99.
// Which tagged images does a draw sample? Shared by the blob decal and the weather textures (weather_textures.inl): both
// keep (binding<<32|element) -> image per descriptor set, and a draw's images come from the sets it binds or from the
// bindless slots its per-draw record names.
using PlacedImages=blobshadow::Placements;
using PushedImages=blobshadow::Slots;
inline uint64_t placedKey(uint32_t binding,uint32_t element){return uint64_t(binding)<<32|element;}
// Does a set the draw binds hold a tagged image? Every bound set except the bindless array (2) counts: that one holds every
// bindless texture. Lock held.
template<class Tagged> bool boundSetHit(const PlacedImages& placed,const VkDescriptorSet (&sets)[8],const PushedImages (&pushed)[8],Tagged&& tagged,unsigned& index){
    for(unsigned i=0;i<8;++i){
        if(i==2)continue;
        bool hit=false;
        if(sets[i]){
            const auto set=placed.find(sets[i]);
            if(set!=placed.end())for(const auto& entry:set->second)if(*entry.second&&tagged(*entry.second))hit=true;
        }
        for(const auto& entry:pushed[i])if(*entry.second&&tagged(*entry.second))hit=true;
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
            if(slot!=slots->second.end()&&*slot->second&&tagged(*slot->second))return true;
        }
        return false;
    }
    return false;
}

namespace blobshadow {
inline uint64_t key(uint32_t binding,uint32_t element){return placedKey(binding,element);}
inline ImageRef identity(State& state,VkImage image){
    const auto old=state.identities.find(image);
    if(old!=state.identities.end())return old->second;
    return state.identities.emplace(image,std::make_shared<VkImage>(image)).first->second;
}
inline Bind* findLocked(Device* dev,VkCommandBuffer cb){
    auto& commands=dev->blobShadow.commands;
    const auto found=commands.find(cb);
    return found==commands.end()?nullptr:&found->second.binding;
}
// Addresses of unordered_map elements survive rehash. Only the cache lives on
// the worker. A successful reset clears the same object, while erasure or
// device destruction invalidates cached addresses on every recording thread.
inline Bind* edit(Device* dev,VkCommandBuffer cb){
    struct Cache {Device* dev;VkCommandBuffer cb;uint64_t epoch;Bind* binding;};
    thread_local Cache cached{};
    const auto epoch=deviceEpoch.load(std::memory_order_acquire);
    if(cached.dev==dev&&cached.cb==cb&&cached.epoch==epoch)return cached.binding;
    std::lock_guard<std::mutex> g(objectLock);
    auto* binding=findLocked(dev,cb);
    if(binding)cached={dev,cb,epoch,binding};
    return binding;
}
inline const Bind& bind(Device* dev,VkCommandBuffer cb){
    if(auto* binding=edit(dev,cb))return *binding;
    static const Bind empty;
    return empty;
}
// The journal lives until reset. Reusable primaries and secondaries may
// execute again after the application has rewritten their staging buffers.
inline void discardUploads(State& state,Bind& b){
    if(b.uploads.empty())return;
    b.uploads.clear();
    state.recorded.fetch_sub(1,std::memory_order_relaxed);
}
inline void forgetProof(State& state,VkImage image){
    const auto found=state.images.find(image);
    if(found==state.images.end())return;
    if(found->second.decal)--state.blobImages;
    state.images.erase(found);
}
inline void record(State& state,Bind& b,Upload write){
    if(!*write.image)return;
    const auto image=*write.image;
    try{
        b.uploads.push_back(std::move(write));
        if(b.uploads.size()==1)state.recorded.fetch_add(1,std::memory_order_relaxed);
    }catch(const std::bad_alloc&){forgetProof(state,image);}
}
inline void write(State& state,VkCommandBuffer cb,VkImage image,VkBuffer source,VkDeviceSize offset){
    const auto command=state.commands.find(cb);
    if(command==state.commands.end()){forgetProof(state,image);return;}
    try{record(state,command->second.binding,{identity(state,image),source,offset});}
    catch(const std::bad_alloc&){forgetProof(state,image);}
}
}

void blobAllocateLocked(Device* dev,VkCommandPool pool,VkCommandBuffer cb){
    auto& state=dev->blobShadow;
    try{
        auto& command=state.commands[cb];
        command.pool=pool;
        command.binding.cb=cb;
    }catch(const std::bad_alloc&){} // An unobserved command keeps its native draws.
}
void blobResetLocked(Device* dev,VkCommandBuffer cb){
    if(auto* b=blobshadow::findLocked(dev,cb)){
        b->clear();
        blobshadow::discardUploads(dev->blobShadow,*b);
    }
}
void blobExecuteCommands(Device* dev,VkCommandBuffer cb,uint32_t count,const VkCommandBuffer* list){
    auto& state=dev->blobShadow;
    if(!state.tracking.load(std::memory_order_relaxed))return;
    auto* b=blobshadow::edit(dev,cb);
    if(b)b->clear();
    if(!state.recorded.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(objectLock);
    for(uint32_t i=0;i<count;++i)if(auto* child=blobshadow::findLocked(dev,list[i])){
        if(child==b)continue;
        for(const auto& write:child->uploads){
            if(b)blobshadow::record(state,*b,write);
            else blobshadow::forgetProof(state,*write.image);
        }
    }
}
void blobFreeLocked(Device* dev,uint32_t count,const VkCommandBuffer* list){
    auto& state=dev->blobShadow;
    const auto before=state.commands.size();
    for(uint32_t i=0;i<count;++i)if(auto it=state.commands.find(list[i]);it!=state.commands.end()){
        blobshadow::discardUploads(state,it->second.binding);
        state.commands.erase(it);
    }
    if(state.commands.size()!=before)deviceEpoch.fetch_add(1,std::memory_order_release);
}
void blobPoolLocked(Device* dev,VkCommandPool pool,bool destroy){
    auto& state=dev->blobShadow;
    bool erased=false;
    for(auto i=state.commands.begin();i!=state.commands.end();){
        if(i->second.pool!=pool){++i;continue;}
        blobshadow::discardUploads(state,i->second.binding);
        if(destroy){i=state.commands.erase(i);erased=true;}
        else{i->second.binding.clear();++i;}
    }
    if(erased)deviceEpoch.fetch_add(1,std::memory_order_release);
}

void blobSetGoneLocked(Device* dev,VkDescriptorSet set){
    dev->sets.erase(set);
    dev->blobShadow.placed.erase(set);
    if(dev->skyTextures.starSet==set)dev->skyTextures.starSet=VK_NULL_HANDLE;
    if(dev->skyTextures.canopySet==set)dev->skyTextures.canopySet=VK_NULL_HANDLE;
}

void blobImageGoneLocked(Device* dev,VkImage image){
    auto& state=dev->blobShadow;
    blobshadow::forgetProof(state,image);
    if(const auto slot=state.identities.find(image);slot!=state.identities.end()){
        *slot->second=VK_NULL_HANDLE;
        state.identities.erase(slot);
        dev->skyTextures.starSet=VK_NULL_HANDLE;
    }
}

// CreateImage hook; the caller holds no lock.
void blobImageCreated(Device* dev,VkImage image,const VkImageCreateInfo& info){
    if(!dev->blobShadow.tracking.load(std::memory_order_relaxed)&&!shadowsFamilyOn()&&!screenWeatherFamilyOn()&&!skyFamilyOn()&&!lightsFamilyOn()&&!stockMaterialsStartup&&!tideglassFamilyOn())return;
    dev->blobShadow.tracking.store(true,std::memory_order_relaxed);
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    blobImageGoneLocked(dev,image);
    if(shadowsFamilyOn()&&info.imageType==VK_IMAGE_TYPE_2D&&info.extent.width==32&&info.extent.height==32&&info.arrayLayers==1&&
       (info.usage&VK_IMAGE_USAGE_SAMPLED_BIT)&&nlvk::blob::isCandidateFormat(unsigned(info.format)))
        try{s.images.emplace(image,blobshadow::Image{info.format});}
        catch(const std::bad_alloc&){} // Missing proof always keeps the native draw.
}

// Observe base-level writes in recording order. An unsubmitted copy must
// never make another command buffer hide an ordinary draw.
template<class Copy>
void blobUpload(Device* dev,VkCommandBuffer cb,VkBuffer source,VkImage image,uint32_t count,const Copy* regions){
    auto& s=dev->blobShadow;
    if(!s.tracking.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(objectLock);
    if(!s.images.count(image))return;
    for(uint32_t i=0;i<count;++i){
        const auto& r=regions[i];
        if(r.imageSubresource.mipLevel)continue;
        const bool full=r.imageSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT&&r.imageSubresource.layerCount==1&&
            !r.imageOffset.x&&!r.imageOffset.y&&!r.imageOffset.z&&r.imageExtent.width==32&&r.imageExtent.height==32&&
            r.imageExtent.depth==1&&(!r.bufferRowLength||r.bufferRowLength==32);
        blobshadow::write(s,cb,image,full?source:VK_NULL_HANDLE,r.bufferOffset);
    }
}
template<class Region>
void blobOverwrite(Device* dev,VkCommandBuffer cb,VkImage image,uint32_t count,const Region* regions){
    auto& s=dev->blobShadow;
    if(!s.tracking.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(objectLock);
    if(!s.images.count(image))return;
    for(uint32_t i=0;i<count;++i){
        if constexpr(std::is_same_v<Region,VkImageSubresourceRange>){
            if(regions[i].baseMipLevel)continue;
        }else if(regions[i].dstSubresource.mipLevel)continue;
        blobshadow::write(s,cb,image,VK_NULL_HANDLE,0);
        return;
    }
}

// Snapshot mapped bytes before the driver can signal the application's
// fence. The callback may reset a pool, reuse raw handles or submit newer
// writes before returning. Never hold objectLock across it.
template<class Submit,class Send>
VkResult blobSubmit(Device* dev,uint32_t count,const Submit* batches,Send&& send){
    auto& s=dev->blobShadow;
    if(!s.recorded.load(std::memory_order_relaxed))return send();
    struct Result {blobshadow::ImageRef image;bool decal;};
    std::vector<Result> results;
    uint64_t serial=0;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto observe=[&](VkCommandBuffer cb){
            const auto* binding=blobshadow::findLocked(dev,cb);
            if(!binding)return;
            for(const auto& write:binding->uploads){
                const auto image=*write.image;
                const auto found=s.images.find(image);
                if(found==s.images.end())continue;
                const auto format=unsigned(found->second.format);
                const size_t need=nlvk::blob::levelBytes(format);
                const auto* bytes=write.source?bufferBytes(dev,write.source,write.offset,need):nullptr;
                if(write.source&&!bytes&&s.logged++<40)
                    logf("BLOBSHADOW upload unreadable image=%llx format=%u",hid(image),format);
                try{results.push_back({write.image,bytes&&nlvk::blob::isBlob(format,bytes,need)});}
                catch(const std::bad_alloc&){blobshadow::forgetProof(s,image);}
            }
        };
        for(uint32_t i=0;i<count;++i){
            const auto& batch=batches[i];
            if constexpr(std::is_same_v<Submit,VkSubmitInfo>){
                for(uint32_t k=0;k<batch.commandBufferCount;++k)observe(batch.pCommandBuffers[k]);
            }else{
                for(uint32_t k=0;k<batch.commandBufferInfoCount;++k)observe(batch.pCommandBufferInfos[k].commandBuffer);
            }
        }
        if(!results.empty())serial=++s.nextWrite;
    }
    const auto result=send();
    if(result==VK_SUCCESS&&!results.empty()){
        std::lock_guard<std::mutex> g(objectLock);
        for(const auto& write:results){
            const auto image=*write.image;
            const auto found=s.images.find(image);
            if(found==s.images.end()||found->second.lastWrite>serial)continue;
            auto& candidate=found->second;
            candidate.lastWrite=serial;
            if(candidate.decal==write.decal)continue;
            candidate.decal=write.decal;
            if(write.decal){
                ++s.blobImages;
                logf("BLOBSHADOW decal image=%llx format=%d",hid(image),int(candidate.format));
            }else --s.blobImages;
        }
    }
    return result;
}

bool blobProven(const blobshadow::State& s,const blobshadow::Bind& b,VkImage image){
    const auto found=s.images.find(image);
    if(found==s.images.end()||!found->second.decal)return false;
    // A draw recorded after a write to its own input has no committed
    // evidence for the replacement yet. Defer filtering to a later recording.
    for(const auto& write:b.uploads)if(*write.image==image)return false;
    return true;
}

// UpdateDescriptorSets hook; the caller holds no lock. Tracks which (binding, element) of each set holds a candidate image.
// Records, or clears, the candidate image behind `imageView` at (set, key). Lock held.
// The descriptor tracker also keeps the images the weather tags may name (weather_textures.inl).
bool blobTracked(Device* dev,const blobshadow::State& s,VkImage image){return s.images.count(image)||dev->weatherLens.textures.images.count(image)||dev->skyTextures.images.count(image)||dev->liquidTextures.images.count(image);}
void blobPlace(Device* dev,blobshadow::State& s,VkDescriptorSet set,uint64_t key,VkImageView imageView,unsigned type){
    if(type!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)return;
    const auto view=dev->views.find(imageView);
    if(set==dev->skyTextures.starSet)dev->skyTextures.starSet=VK_NULL_HANDLE;
    if(set==dev->skyTextures.canopySet)dev->skyTextures.canopySet=VK_NULL_HANDLE;
    if(view!=dev->views.end()&&blobTracked(dev,s,view->second.image)){
        try{s.placed[set][key]=blobshadow::identity(s,view->second.image);return;}
        catch(const std::bad_alloc&){} // Forget a previous match even if metadata allocation fails.
    }
    if(const auto found=s.placed.find(set);found!=s.placed.end())found->second.erase(key);
}
// The stock draw record uses one buffer per binding. Both direct writes and
// templates must replace the same observation before descriptor copies run.
bool trackedBufferType(VkDescriptorType type){
    return type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER||type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC||
           type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER||type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}
void setBufferLocked(Device* dev,VkDescriptorSet set,SetBinding value){
    try{
        auto& list=dev->sets[set];
        for(auto& b:list)if(b.binding==value.binding){b=value;return;}
        list.push_back(value);
    }catch(const std::bad_alloc&){
        // Replacing a known binding never allocates. The missing binding
        // stays unknown and independent observations remain usable.
        const auto it=dev->sets.find(set);
        if(it!=dev->sets.end()&&it->second.empty())dev->sets.erase(it);
    }
}
void copyBufferLocked(Device* dev,const VkCopyDescriptorSet& copy){
    // A copy from another array element has no tracked source. Never keep
    // the previous row buffer when element zero was overwritten.
    if(!copy.descriptorCount)return;
    bool preserveFirst=copy.dstArrayElement!=0;
    if(!preserveFirst&&!copy.srcArrayElement){
        const auto source=dev->sets.find(copy.srcSet);
        if(source!=dev->sets.end())for(auto value:source->second)if(value.binding==copy.srcBinding){
            value.binding=copy.dstBinding;
            setBufferLocked(dev,copy.dstSet,value);
            preserveFirst=true;
            break;
        }
    }
    if(preserveFirst&&copy.descriptorCount==1)return;
    const auto target=dev->sets.find(copy.dstSet);
    if(target==dev->sets.end())return;
    auto& list=target->second;
    // A sampler array copy must not discard unrelated buffers with higher binding numbers.
    if(std::none_of(list.begin(),list.end(),[&](const SetBinding& b){return b.binding==copy.dstBinding;}))return;
    list.erase(std::remove_if(list.begin(),list.end(),[&](const SetBinding& b){
        return b.binding>=copy.dstBinding&&b.binding-copy.dstBinding<copy.descriptorCount&&
               (!preserveFirst||b.binding!=copy.dstBinding);
    }),list.end());
}
void blobDescriptors(Device* dev,uint32_t count,const VkWriteDescriptorSet* writes,uint32_t copies,const VkCopyDescriptorSet* sources){
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    const bool tracking=s.tracking.load(std::memory_order_relaxed);
    for(uint32_t n=0;n<count;++n){
        const auto& w=writes[n];
        if(trackedBufferType(w.descriptorType)){
            if(!w.dstArrayElement)for(uint32_t i=0;i<w.descriptorCount;++i){
                const auto& b=w.pBufferInfo[i];
                setBufferLocked(dev,w.dstSet,{w.dstBinding+i,w.descriptorType,b.buffer,b.offset,b.range});
            }
            continue;
        }
        if(!tracking)continue;
        if(!w.pImageInfo||(w.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE&&
                           w.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE&&w.descriptorType!=VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT))continue;
        for(uint32_t i=0;i<w.descriptorCount;++i){
            blobPlace(dev,s,w.dstSet,blobshadow::key(w.dstBinding,w.dstArrayElement+i),w.pImageInfo[i].imageView,unsigned(w.descriptorType));
        }
    }
    for(uint32_t n=0;n<copies;++n){
        const auto& c=sources[n];
        copyBufferLocked(dev,c);
        if(!tracking)continue;
        if(c.dstSet==dev->skyTextures.starSet)dev->skyTextures.starSet=VK_NULL_HANDLE;
        if(c.dstSet==dev->skyTextures.canopySet)dev->skyTextures.canopySet=VK_NULL_HANDLE;
        for(uint32_t i=0;i<c.descriptorCount;++i){
            const auto from=blobshadow::key(c.srcBinding,c.srcArrayElement+i),to=blobshadow::key(c.dstBinding,c.dstArrayElement+i);
            blobshadow::ImageRef image;
            if(const auto source=s.placed.find(c.srcSet);source!=s.placed.end()){
                const auto at=source->second.find(from);
                if(at!=source->second.end())image=at->second;
            }
            if(image&&*image)try{s.placed[c.dstSet][to]=std::move(image);continue;}
            catch(const std::bad_alloc&){}
            if(const auto set=s.placed.find(c.dstSet);set!=s.placed.end())set->second.erase(to);
        }
    }
}

// Descriptor update templates: the client may write its textures through them. The caller holds no lock.
void blobTemplateCreated(Device* dev,VkDescriptorUpdateTemplate handle,const VkDescriptorUpdateTemplateCreateInfo& info){
    // Templates can predate the first image or shader that enables texture tracking.
    std::lock_guard<std::mutex> g(objectLock);
    try{
        if(info.templateType==VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR)
            dev->blobShadow.pushPoints[handle]=info.pipelineBindPoint;
        else if(info.templateType==VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET&&info.descriptorUpdateEntryCount)
            dev->blobShadow.templates[handle].assign(info.pDescriptorUpdateEntries,info.pDescriptorUpdateEntries+info.descriptorUpdateEntryCount);
    }catch(const std::bad_alloc&){
        // The driver already created this template. Treat a partial entry as
        // unknown so the next update discards stale observations of its set.
        dev->blobShadow.templates.erase(handle);
        dev->blobShadow.pushPoints.erase(handle);
    }
}
void blobTemplateGone(Device* dev,VkDescriptorUpdateTemplate handle){
    std::lock_guard<std::mutex> g(objectLock);
    dev->blobShadow.templates.erase(handle);
    dev->blobShadow.pushPoints.erase(handle);
}
void blobTemplateUpdate(Device* dev,VkDescriptorSet set,VkDescriptorUpdateTemplate handle,const void* data){
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    const auto found=s.templates.find(handle);
    if(found==s.templates.end()||!data){
        blobSetGoneLocked(dev,set);
        dev->aurora.descriptors.erase(set);dev->aurora.allDescriptors.erase(set);
        return;
    }
    const auto* bytes=static_cast<const char*>(data);
    for(const auto& entry:found->second){
        if(trackedBufferType(entry.descriptorType)){
            if(!entry.dstArrayElement)for(uint32_t i=0;i<entry.descriptorCount;++i){
                VkDescriptorBufferInfo b;
                std::memcpy(&b,bytes+entry.offset+size_t(i)*entry.stride,sizeof b);
                setBufferLocked(dev,set,{entry.dstBinding+i,entry.descriptorType,b.buffer,b.offset,b.range});
            }
            continue;
        }
        if(entry.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&entry.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE&&
           entry.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)continue;
        for(uint32_t i=0;i<entry.descriptorCount;++i){
            VkDescriptorImageInfo info;
            std::memcpy(&info,bytes+entry.offset+size_t(i)*entry.stride,sizeof info);
            const auto slot=entry.dstArrayElement+i;
            if(!entry.dstBinding&&entry.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER){
                // Aurora's direct-write observer does not see template writes.
                const auto invalidate=[&](auto& registry){
                    const auto it=registry.find(set);
                    if(it==registry.end())return;
                    const auto old=it->second.find(slot);
                    if(old!=it->second.end()&&old->second!=info.imageView)it->second.erase(old);
                };
                invalidate(dev->aurora.descriptors);invalidate(dev->aurora.allDescriptors);
            }
            blobPlace(dev,s,set,blobshadow::key(entry.dstBinding,slot),info.imageView,unsigned(entry.descriptorType));
        }
    }
}

// CreateShaderModule hook: keeps the code of fragments the fade can rewrite. The caller holds no lock.
void blobModule(Device* dev,const VkShaderModuleCreateInfo* info,VkShaderModule module){
    if(shadowsFamilyOn()||screenWeatherFamilyOn()||skyFamilyOn()||lightsFamilyOn()||stockMaterialsStartup||tideglassFamilyOn())dev->blobShadow.tracking.store(true,std::memory_order_relaxed);   // weather, sky & liquid tags need the bind and descriptor tracking too
    if(!shadowsFamilyOn())return;
    const nlvk::actor_spirv::Module code(info->pCode,info->codeSize/sizeof(uint32_t));
    if(!code.valid||!code.entry(4))return;   // fade() judges the shape when a modulate pipeline is built
    std::lock_guard<std::mutex> g(objectLock);
    dev->blobShadow.fragments[module].assign(info->pCode,info->pCode+info->codeSize/sizeof(uint32_t));
}
void blobModuleGone(Device* dev,VkShaderModule module){
    std::lock_guard<std::mutex> g(objectLock);
    dev->blobShadow.fragments.erase(module);
}

// CreateGraphicsPipelines hook: notes modulate-blend pipelines and, when a fade is wanted, builds the faint twin.
void blobPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    if(!dev->blobShadow.tracking.load(std::memory_order_relaxed)||!info.pColorBlendState||!info.pColorBlendState->attachmentCount||
       !info.pColorBlendState->pAttachments||!info.pStages)return;
    const auto& a=info.pColorBlendState->pAttachments[0];
    if(!nlvk::blob::modulateBlend(a.blendEnable!=0,unsigned(a.colorBlendOp),unsigned(a.srcColorBlendFactor),unsigned(a.dstColorBlendFactor)))return;
    unsigned wanted;
    {std::lock_guard<std::mutex> g(aoLock);wanted=nlvk::blob::effectiveStrength(aoSettings.shadow.blobShadows,aoSettings.shadow.blobStrength);}
    std::vector<uint32_t> faint;
    uint32_t index=~0u;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto& s=dev->blobShadow;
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
    {std::lock_guard<std::mutex> g(objectLock);dev->blobShadow.variants[original]={variant,wanted};}
    logf("BLOBSHADOW faint pipeline=%llx strength=%u",hid(original),wanted);
}
void blobPipelineGone(Device* dev,VkPipeline pipeline){
    VkPipeline variant=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto& s=dev->blobShadow;
        s.modulate.erase(pipeline);
        const auto found=s.variants.find(pipeline);
        if(found==s.variants.end())return;
        variant=found->second.faint;s.variants.erase(found);
    }
    dev->DestroyPipeline(dev->handle,variant,nullptr);
}
void blobShadowFree(Device* dev){
    decltype(dev->blobShadow.variants) variants;
    {
        std::lock_guard<std::mutex> lock(objectLock);
        variants.swap(dev->blobShadow.variants);
    }
    for(const auto& entry:variants)dev->DestroyPipeline(dev->handle,entry.second.faint,nullptr);
}

void blobBindPipeline(Device* dev,VkCommandBuffer cb,VkPipeline pipeline){
    if(!dev->blobShadow.tracking.load(std::memory_order_relaxed))return;
    if(auto* b=blobshadow::edit(dev,cb))b->pipeline=pipeline;
}
void blobBindSets(Device* dev,VkCommandBuffer cb,uint32_t first,uint32_t count,const VkDescriptorSet* list){
    if(!dev->blobShadow.tracking.load(std::memory_order_relaxed)||first>=8)return;
    auto* b=blobshadow::edit(dev,cb);
    if(!b)return;
    for(uint32_t i=first;i<8&&i-first<count;++i){
        b->sets[i]=list?list[i-first]:VK_NULL_HANDLE;
        if(!b->pushed[i].empty())b->pushed[i].clear();
    }
}
// Unparsed push templates replace the affected binding. A stale hit could
// otherwise hide an unrelated native draw.
bool blobPushOther(Device* dev,VkCommandBuffer cb,uint32_t set,VkDescriptorUpdateTemplate handle){
    if(handle){
        std::lock_guard<std::mutex> g(objectLock);
        const auto& points=dev->blobShadow.pushPoints;
        const auto it=points.find(handle);
        if(it!=points.end()&&it->second!=VK_PIPELINE_BIND_POINT_GRAPHICS)return false;
    }
    dev->blobShadow.pushOther.fetch_add(1,std::memory_order_relaxed);
    blobBindSets(dev,cb,set,1,nullptr);
    return true;
}
void blobPush(Device* dev,VkCommandBuffer cb,uint32_t set,uint32_t count,const VkWriteDescriptorSet* writes){
    if(!dev->blobShadow.tracking.load(std::memory_order_relaxed)||set>=8||!count)return;
    if(!writes){blobPushOther(dev,cb,set,VK_NULL_HANDLE);return;}
    auto* binding=blobshadow::edit(dev,cb);
    if(!binding)return;
    auto& b=*binding;
    b.sets[set]=VK_NULL_HANDLE;
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    for(uint32_t n=0;n<count;++n){
        const auto& w=writes[n];
        if(w.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)continue;
        if(!w.pImageInfo){b.pushed[set].clear();return;}
        for(uint32_t i=0;i<w.descriptorCount;++i){
            const auto key=blobshadow::key(w.dstBinding,w.dstArrayElement+i);
            const auto view=dev->views.find(w.pImageInfo[i].imageView);
            if(view!=dev->views.end()&&blobTracked(dev,s,view->second.image)){
                try{b.pushed[set][key]=blobshadow::identity(s,view->second.image);continue;}
                catch(const std::bad_alloc&){}
            }
            b.pushed[set].erase(key);
        }
    }
}

// Does the draw sample the decal through a set of its own (the stock inline path: the textures are written to a small set just
// before the draw, the per-draw record unused)? Every bound set except the bindless array counts. Lock held.
bool blobInlineDecal(blobshadow::State& s,const blobshadow::Bind& b,unsigned& index){
    return boundSetHit(s.placed,b.sets,b.pushed,[&](VkImage image){return blobProven(s,b,image);},index);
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
    return recordHit(dev,s.placed,b.sets,firstInstance,[&](VkImage image){return blobProven(s,b,image);});
}

// The action for a draw known to sample the decal. Lock held.
BlobDraw blobDecide(blobshadow::State& s,const blobshadow::Bind& b,unsigned strength){
    BlobDraw result;
    const bool modulate=s.modulate.count(b.pipeline)!=0;
    VkPipeline faint=VK_NULL_HANDLE;
    const auto variant=s.variants.find(b.pipeline);
    if(variant!=s.variants.end()&&variant->second.strength==strength)faint=variant->second.faint;
    s.seen.fetch_add(1,std::memory_order_relaxed);
    switch(nlvk::blob::action(strength,modulate,true)){
        case nlvk::blob::Action::Skip:result.skip=true;s.skipped.fetch_add(1,std::memory_order_relaxed);break;
        case nlvk::blob::Action::Faint:
            // Without a faint twin (strength changed since the pipeline was made) the decal stays as drawn.
            if(faint){result.faint=faint;result.original=b.pipeline;s.faded.fetch_add(1,std::memory_order_relaxed);}
            break;
        case nlvk::blob::Action::Draw:break;
    }
    return result;
}

// What to do with a direct draw whose per-draw record starts at `firstInstance`.
BlobDraw blobDraw(Device* dev,VkCommandBuffer cb,uint32_t firstInstance,uint32_t count){
    const unsigned strength=dev->host.temporal.shadows.blob();
    if(strength==nlvk::ShadowHandoff::Native)return {};
    const auto& b=blobshadow::bind(dev,cb);
    if(b.cb!=cb||!b.pipeline)return {};
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    if(!s.blobImages)return {};
    if(!blobInlineHit(s,b,count,firstInstance,"draw")&&!blobRecordDecal(dev,s,b,firstInstance))return {};
    return blobDecide(s,b,strength);
}

// An indirect draw. When the decal is bound through set 0 or 1 every command of the call samples it, so the whole call is
// hidden or faded. A decal named only by a per-draw record stays as drawn: hiding it would need the call split.
BlobDraw blobIndirect(Device* dev,VkCommandBuffer cb,uint32_t count){
    const unsigned strength=dev->host.temporal.shadows.blob();
    if(strength==nlvk::ShadowHandoff::Native)return {};
    const auto& b=blobshadow::bind(dev,cb);
    if(b.cb!=cb||!b.pipeline)return {};
    std::lock_guard<std::mutex> g(objectLock);
    auto& s=dev->blobShadow;
    if(!s.blobImages||!blobInlineHit(s,b,count,0,"indirect"))return {};
    return blobDecide(s,b,strength);
}

// A negative user choice (e.g. BlobShadows=0) takes effect even without a
// replacement. An automatic fade needs recorded, resolved and submitted actors.
nlvk::ShadowHandoff::Policy shadowPolicy(const nlvk::AoSettings& s,bool hideTerrain,bool covered){
    const bool on=shadowsFamilyOn()&&layerEffectsOn.load(std::memory_order_relaxed);
    const bool fade=nlvk::blob::filterActive(on,s.shadow.blobShadows,covered,s.actorShadows);
    return {on&&hideTerrain,fade?nlvk::blob::effectiveStrength(s.shadow.blobShadows,s.shadow.blobStrength):nlvk::ShadowHandoff::Native};
}

// Reserve the generation under aoLock with the settings used for this recording.
nlvk::ShadowHandoff::Pending beginShadowHandoff(Device* dev,const nlvk::AoSettings& s,bool explicitTerrain,bool replacedTerrain){
    bool fixtureCoverage=false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* knob=std::getenv("NORTHLIGHT_TEST_BLOB_TERRAIN_SHADOW"))fixtureCoverage=*knob=='1';
    const bool on=shadowsFamilyOn()&&layerEffectsOn.load(std::memory_order_relaxed);
    const unsigned effective=nlvk::blob::effectiveStrength(s.shadow.blobShadows,s.shadow.blobStrength);
    logf("BLOBSHADOW fixture family=%d blobShadows=%d actorShadows=%d terrain=%d effective=%u",on?1:0,s.shadow.blobShadows?1:0,s.actorShadows?1:0,fixtureCoverage?1:0,effective);
#endif
    return dev->host.temporal.shadows.begin(shadowPolicy(s,explicitTerrain,fixtureCoverage),shadowPolicy(s,replacedTerrain,true));
}

// Reporting may acquire objectLock. Keep it outside the settings snapshot.
void reportShadowHandoff(Device* dev){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    auto& state=dev->blobShadow;
    auto& handoff=dev->host.temporal.shadows;
    const bool on=shadowsFamilyOn()&&layerEffectsOn.load(std::memory_order_relaxed);
    const bool hidden=handoff.hideTerrain();
    if(state.lastTerrainLog.exchange(hidden,std::memory_order_relaxed)!=hidden)logf("TERRAINSHADOW hidden=%d",int(hidden));
    if(on&&(state.frames.fetch_add(1,std::memory_order_relaxed)+1)%600==0&&NorthlightDiagnostics::enabled()){
        const unsigned strength=handoff.blob();
        unsigned images;
        {std::lock_guard<std::mutex> g(objectLock);images=state.blobImages;}
        const unsigned skipped=state.skipped.exchange(0),faded=state.faded.exchange(0),seen=state.seen.exchange(0),
                       pushOther=state.pushOther.exchange(0);
        logf("BLOBSHADOW images=%u action=%s strength=%u draws=%u hidden=%u faint=%u pushother=%u",images,
             strength==nlvk::ShadowHandoff::Native?"off":strength==0?"hide":strength<100?"faint":"keep",
             strength==nlvk::ShadowHandoff::Native?100u:strength,seen,skipped,faded,pushOther);
    }
}
