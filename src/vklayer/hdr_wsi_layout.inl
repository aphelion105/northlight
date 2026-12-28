// Translate the stock presentation boundary, never the application's handles
// or pipeline attachment formats. Layouts do not affect pass compatibility.
bool hdrProxyLayout(VkImageLayout& layout){
    if(layout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)return false;
    layout=VK_IMAGE_LAYOUT_GENERAL;
    return true;
}

template<class Create,class Info>
VkResult hdrWsiPass(Device* dev,Create create,const Info* info,const VkAllocationCallbacks* alloc,VkRenderPass* out){
    const VkResult result=create(dev->handle,info,alloc,out);
    if(result!=VK_SUCCESS||!dev->hdrWsi.formatProperties)return result;
    // Stock uses a classic render pass. Also cover render pass 2 clients with
    // the same present boundary, including render passes cached across resizes.
    using Attachment=std::remove_cv_t<std::remove_pointer_t<decltype(info->pAttachments)>>;
    std::vector<Attachment> attachments;
    for(uint32_t i=0;i<info->attachmentCount;++i){
        const auto& a=info->pAttachments[i];
        if(a.initialLayout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR&&a.finalLayout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)continue;
        if(attachments.empty())attachments.assign(info->pAttachments,info->pAttachments+info->attachmentCount);
        hdrProxyLayout(attachments[i].initialLayout);
        hdrProxyLayout(attachments[i].finalLayout);
    }
    if(attachments.empty())return result;
    Info proxy=*info;
    proxy.pAttachments=attachments.data();
    VkRenderPass pass=VK_NULL_HANDLE;
    const VkResult made=create(dev->handle,&proxy,nullptr,&pass);
    if(made!=VK_SUCCESS){
        dev->hdrWsi.failed=true;
        if(!dev->hdrWsi.hasProxies)return result;
        dev->DestroyRenderPass(dev->handle,*out,alloc);
        *out=VK_NULL_HANDLE;
        return made;
    }
    std::lock_guard<std::mutex> guard(objectLock);
    dev->hdrWsi.passes.emplace(*out,pass);
    return result;
}

void hdrWsiPassGone(Device* dev,VkRenderPass pass){
    VkRenderPass copy=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        const auto it=dev->hdrWsi.passes.find(pass);
        if(it==dev->hdrWsi.passes.end())return;
        copy=it->second;
        dev->hdrWsi.passes.erase(it);
    }
    dev->DestroyRenderPass(dev->handle,copy,nullptr);
}

VkRenderPassBeginInfo hdrWsiBegin(Device* dev,const VkRenderPassBeginInfo& begin){
    auto info=begin;
    auto& wsi=dev->hdrWsi;
    if(!wsi.hasProxies)return info;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto pass=wsi.passes.find(begin.renderPass);
    if(pass==wsi.passes.end())return info;
    auto proxy=[&](VkImageView view){
        const auto v=dev->views.find(view);
        return v!=dev->views.end()&&wsi.proxies.count(v->second.image);
    };
    const auto fb=dev->framebuffers.find(begin.framebuffer);
    if(fb!=dev->framebuffers.end()){
        if(std::any_of(fb->second.views.begin(),fb->second.views.end(),proxy))info.renderPass=pass->second;
    }else{
        for(auto* p=static_cast<const VkBaseInStructure*>(begin.pNext);p;p=p->pNext)
            if(p->sType==VK_STRUCTURE_TYPE_RENDER_PASS_ATTACHMENT_BEGIN_INFO){
                const auto& a=*reinterpret_cast<const VkRenderPassAttachmentBeginInfo*>(p);
                for(uint32_t i=0;i<a.attachmentCount;++i)if(proxy(a.pAttachments[i]))info.renderPass=pass->second;
            }
    }
    return info;
}

template<class Barrier>
const Barrier* hdrWsiBarriers(Device* dev,uint32_t count,const Barrier* barriers,std::vector<Barrier>& storage){
    if(!dev->hdrWsi.hasProxies)return barriers;
    for(uint32_t i=0;i<count;++i){
        const auto& b=barriers[i];
        if(b.oldLayout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR&&b.newLayout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)continue;
        std::lock_guard<std::mutex> guard(objectLock);
        if(!dev->hdrWsi.proxies.count(b.image))continue;
        if(storage.empty())storage.assign(barriers,barriers+count);
        hdrProxyLayout(storage[i].oldLayout);
        hdrProxyLayout(storage[i].newLayout);
    }
    return storage.empty()?barriers:storage.data();
}

template<class Submit>
void hdrWsiDependencies(Device* dev,uint32_t count,const VkDependencyInfo* infos,Submit submit){
    if(!dev->hdrWsi.hasProxies||!infos||!count){submit(infos);return;}
    VkDependencyInfo first=*infos;
    std::vector<VkDependencyInfo> many;
    std::vector<VkImageMemoryBarrier2> single;
    std::vector<std::vector<VkImageMemoryBarrier2>> storage;
    if(count>1){
        many.assign(infos,infos+count);
        storage.resize(count);
    }
    VkDependencyInfo* deps=count>1?many.data():&first;
    for(uint32_t i=0;i<count;++i){
        auto& d=deps[i];
        d.pImageMemoryBarriers=hdrWsiBarriers(dev,d.imageMemoryBarrierCount,d.pImageMemoryBarriers,count>1?storage[i]:single);
    }
    submit(deps);
}
