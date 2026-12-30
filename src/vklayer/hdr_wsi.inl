// Stock Vulkan keeps its own UNORM final pass, UI and overlays. Present on
// the graphics queue composites the interface before the final scRGB or HDR10 transfer.
float hdrWsiMonitor(VkSurfaceKHR surface){
    HWND window=nullptr;
    {
        std::lock_guard<std::mutex> guard(overlaySurfaceLock());
        const auto it=overlaySurfaces().find(surface);
        if(it==overlaySurfaces().end())return 0.f;
        window=it->second;
    }
    // Load the system DLL only for the monitor query, never on a frame path.
    const HMODULE module=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!module)return 0.f;
    using CreateFactory=HRESULT(WINAPI*)(REFIID,void**);
    const auto create=reinterpret_cast<CreateFactory>(reinterpret_cast<void*>(GetProcAddress(module,"CreateDXGIFactory1")));
    IDXGIFactory1* factory=nullptr;
    float peak=0.f;
    bool active=false;
    if(create&&SUCCEEDED(create(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory)))){
        active=NorthlightHdrDisplay::advancedOutput(factory,window,peak);
        factory->Release();
    }
    FreeLibrary(module);
    // A nonzero sentinel outside the valid range asks outputNits for its
    // unmeasured default while keeping HDR enabled on this Windows output.
    return active?(peak>0.f?peak:1.f):0.f;
}

float hdrWsiCandidate(Device* dev,const VkSwapchainCreateInfoKHR& info,VkSurfaceFormatKHR& chosen){
    const auto& wsi=dev->hdrWsi;
    constexpr VkImageUsageFlags allowed=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|
        VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    if(wsi.failed||!layerHdrRequested()||!wsi.surfaceSupport||!wsi.formatProperties||!dev->getSurfaceFormats||
       !dev->GetSwapchainImagesKHR||wsi.family==VK_QUEUE_FAMILY_IGNORED||info.flags||info.pNext||
       info.imageArrayLayers!=1||info.imageSharingMode!=VK_SHARING_MODE_EXCLUSIVE||(info.imageUsage&~allowed)||
       info.imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR||overlayFormatKind(info.imageFormat)!=1||
       info.compositeAlpha!=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR||
       info.presentMode==VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR||
       info.presentMode==VK_PRESENT_MODE_SHARED_CONTINUOUS_REFRESH_KHR)return 0.f;
    {
        std::lock_guard<std::mutex> guard(dev->presentationLock);
        if(wsi.current&&wsi.current!=info.oldSwapchain)return 0.f;
    }
    VkBool32 supported=VK_FALSE;
    if(wsi.surfaceSupport(dev->physical,wsi.family,info.surface,&supported)!=VK_SUCCESS||!supported)return 0.f;
    // A compute-only family may advertise present support while all game
    // presents use the graphics family. Validate the actual queue at submit.
    VkFormatProperties format{};
    wsi.formatProperties(dev->physical,info.imageFormat,&format);
    constexpr VkFormatFeatureFlags needed=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if((format.optimalTilingFeatures&needed)!=needed)return 0.f;
    uint32_t count=0;
    if(dev->getSurfaceFormats(dev->physical,info.surface,&count,nullptr)!=VK_SUCCESS||!count||count>256)return 0.f;
    std::vector<VkSurfaceFormatKHR> formats(count);
    if(dev->getSurfaceFormats(dev->physical,info.surface,&count,formats.data())!=VK_SUCCESS)return 0.f;
    chosen=NorthlightVulkanHdr::select(formats.data(),count,layerHdrColorSpacePq(),[&](VkFormat value){
        VkFormatProperties props{};
        wsi.formatProperties(dev->physical,value,&props);
        return (props.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)!=0;
    });
    if(chosen.format==VK_FORMAT_UNDEFINED)return 0.f;
    return hdrWsiMonitor(info.surface);
}

void hdrWsiFree(Device* dev,HdrWsiSwap& swap){
    const VkDevice h=dev->handle;
    if(swap.pool)dev->DestroyCommandPool(h,swap.pool,nullptr);
    std::lock_guard<std::mutex> guard(hostLock);
    for(auto& image:swap.images){
        const VkImageView view=image.frame.world.key.color;
        hostFreeFrame(dev,image.frame);
        if(image.timer.pool)dev->DestroyQueryPool(h,image.timer.pool,nullptr);
        if(view)dev->DestroyImageView(h,view,nullptr);
        hostFreeImage(dev,image.proxy);
        if(image.done)dev->DestroySemaphore(h,image.done,nullptr);
        if(image.fence)dev->DestroyFence(h,image.fence,nullptr);
    }
}

bool hdrWsiBuild(Device* dev,const VkSwapchainCreateInfoKHR& info,VkSwapchainKHR chain,VkFormat format,HdrWsiSwap& swap){
    const VkDevice h=dev->handle;
    uint32_t count=0;
    if(dev->GetSwapchainImagesKHR(h,chain,&count,nullptr)!=VK_SUCCESS||!count||count>64)return false;
    std::vector<VkImage> images(count);
    if(dev->GetSwapchainImagesKHR(h,chain,&count,images.data())!=VK_SUCCESS||!count)return false;
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex=dev->hdrWsi.family;
    if(dev->CreateCommandPool(h,&pool,nullptr,&swap.pool)!=VK_SUCCESS)return false;
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.viewType=VK_IMAGE_VIEW_TYPE_2D;
    view.format=format;
    view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    swap.images.resize(count);
    for(uint32_t i=0;i<count;++i){
        auto& image=swap.images[i];
        auto& f=image.frame;
        f.presentationTimer=&image.timer;
        auto& w=f.world;
        w.key.w=info.imageExtent.width;
        w.key.h=info.imageExtent.height;
        w.key.area=w.area={{0,0},info.imageExtent};
        w.key.colorLayout=w.colorLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        w.colorFormat=view.format;
        view.image=w.colorImage=images[i];
        if(!hostImage(dev,w.key.w,w.key.h,info.imageFormat,image.proxy,info.imageUsage|VK_IMAGE_USAGE_SAMPLED_BIT)||
           dev->CreateImageView(h,&view,nullptr,&w.key.color)!=VK_SUCCESS||
           !hostCreateRegs(dev,f.regs,f.regsMemory)||
           !overlayCommandBuffer(dev,swap.pool,image.command)||
           dev->CreateFence(h,&fence,nullptr,&image.fence)!=VK_SUCCESS||
           dev->CreateSemaphore(h,&semaphore,nullptr,&image.done)!=VK_SUCCESS)return false;
        w.key.owner=image.command;
        f.ok=true;
    }
    return true;
}

VkResult hdrWsiCreate(Device* dev,const VkSwapchainCreateInfoKHR& info,const VkAllocationCallbacks* alloc,VkSwapchainKHR* out,VkSurfaceFormatKHR& surface){
    auto& wsi=dev->hdrWsi;
    VkSurfaceFormatKHR target{};
    float peak=hdrWsiCandidate(dev,info,target);
    if(peak>0.f){
        std::lock_guard<std::mutex> guard(hostLock);
        if(!hostInit(dev))peak=0.f;
    }
    if(peak>0.f&&wsi.multipleQueues&&!wsi.timeline.load()){
        const VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,nullptr,VK_SEMAPHORE_TYPE_TIMELINE,0};
        const VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
        VkSemaphore timeline=VK_NULL_HANDLE,empty=VK_NULL_HANDLE;
        if(dev->CreateSemaphore(dev->handle,&create,nullptr,&timeline)!=VK_SUCCESS)peak=0.f;
        else if(!wsi.timeline.compare_exchange_strong(empty,timeline))dev->DestroySemaphore(dev->handle,timeline,nullptr);
    }
    if(info.oldSwapchain){
        std::lock_guard<std::mutex> guard(dev->presentationLock);
        if(wsi.current==info.oldSwapchain){wsi.current=VK_NULL_HANDLE;wsi.peak=0.f;++wsi.generation;}
    }
    if(peak<=0.f)return dev->CreateSwapchainKHR(dev->handle,&info,alloc,out);
    auto real=info;
    real.imageFormat=target.format;
    real.imageColorSpace=target.colorSpace;
    real.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkSwapchainKHR chain=VK_NULL_HANDLE;
    const VkResult made=dev->CreateSwapchainKHR(dev->handle,&real,alloc,&chain);
    if(made==VK_SUCCESS){
        auto swap=std::make_unique<HdrWsiSwap>();
        swap->peak=peak;
        if(hdrWsiBuild(dev,info,chain,target.format,*swap)){
            {
                std::lock_guard<std::mutex> guard(objectLock);
                for(const auto& image:swap->images)wsi.proxies.insert(image.proxy.image);
                wsi.hasProxies=true;
            }
            logf("HDR WSI %s active %ux%u images=%zu proxy=%d displayPeak=%.1f",NorthlightVulkanHdr::hdr10(target)?"HDR10":"scRGB",
                 info.imageExtent.width,info.imageExtent.height,swap->images.size(),int(info.imageFormat),peak);
            {
                std::lock_guard<std::mutex> guard(dev->presentationLock);
                swap->generation=++wsi.generation;
                wsi.swaps.emplace(chain,std::move(swap));
                wsi.current=chain;
                wsi.peak=peak;
            }
            surface={real.imageFormat,real.imageColorSpace};
            *out=chain;
            return VK_SUCCESS;
        }
        hdrWsiFree(dev,*swap);
        dev->DestroySwapchainKHR(dev->handle,chain,alloc);
    }else if(made==VK_ERROR_DEVICE_LOST||made==VK_ERROR_SURFACE_LOST_KHR||made==VK_ERROR_OUT_OF_DATE_KHR)return made;
    // oldSwapchain was retired by the first driver call, even on failure.
    auto fallback=info;
    fallback.oldSwapchain=VK_NULL_HANDLE;
    logf("HDR WSI unavailable, retrying SDR (create result %d)",int(made));
    return dev->CreateSwapchainKHR(dev->handle,&fallback,alloc,out);
}

void hdrWsiSwapchainGone(Device* dev,VkSwapchainKHR chain){
    auto& wsi=dev->hdrWsi;
    std::unique_ptr<HdrWsiSwap> swap;
    {
        std::lock_guard<std::mutex> guard(dev->presentationLock);
        const auto it=wsi.swaps.find(chain);
        if(it==wsi.swaps.end())return;
        swap=std::move(it->second);
        wsi.swaps.erase(it);
        if(wsi.current==chain){wsi.current=VK_NULL_HANDLE;wsi.peak=0.f;++wsi.generation;}
    }
    {
        std::lock_guard<std::mutex> guard(objectLock);
        for(const auto& image:swap->images)wsi.proxies.erase(image.proxy.image);
        wsi.hasProxies=!wsi.proxies.empty();
    }
    hdrWsiFree(dev,*swap);
}

void hdrWsiDeviceGone(Device* dev){
    auto& wsi=dev->hdrWsi;
    if(wsi.swaps.empty()&&wsi.passes.empty()&&!wsi.timeline.load())return;
    dev->DeviceWaitIdle(dev->handle);
    for(auto& entry:wsi.swaps){
        overlaySwapchainGone(dev,entry.first);
        hdrWsiFree(dev,*entry.second);
    }
    for(auto& entry:wsi.passes)dev->DestroyRenderPass(dev->handle,entry.second,nullptr);
    if(const auto timeline=wsi.timeline.load())dev->DestroySemaphore(dev->handle,timeline,nullptr);
    wsi.swaps.clear();
    wsi.passes.clear();
}

bool hdrWsiProxy(Device* dev,VkSwapchainKHR chain){
    std::lock_guard<std::mutex> guard(dev->presentationLock);
    return dev->hdrWsi.swaps.count(chain)!=0;
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice device,VkSwapchainKHR chain,uint32_t* count,VkImage* images){
    auto* dev=deviceOf(device);
    {
        std::lock_guard<std::mutex> guard(dev->presentationLock);
        const auto it=dev->hdrWsi.swaps.find(chain);
        if(it!=dev->hdrWsi.swaps.end()){
            const auto& slots=it->second->images;
            const uint32_t size=uint32_t(slots.size());
            *count=images?std::min(*count,size):size;
            if(images)for(uint32_t i=0;i<*count;++i)images[i]=slots[i].proxy.image;
            return *count<size?VK_INCOMPLETE:VK_SUCCESS;
        }
    }
    return dev->GetSwapchainImagesKHR(device,chain,count,images);
}

// Called only after the existing submission fence signals. Never wait for a
// query or read one from a recording that did not make it onto the queue.
void hdrWsiHarvest(Device* dev,const HdrWsiTimer& timer){
    if(!timer.count||nlvk::freshGpuMs(0,timer.issuedAt,GetTickCount64())<0)return;
    uint64_t ticks[2*HdrWsiTimer::Capacity];
    const VkResult result=dev->GetQueryPoolResults(dev->handle,timer.pool,0,2*timer.count,
        sizeof ticks,ticks,sizeof ticks[0],VK_QUERY_RESULT_64_BIT);
    std::lock_guard<std::mutex> guard(hostLock);
    auto& output=dev->hdrWsi.timings;
    output.partial|=timer.overflow||result!=VK_SUCCESS;
    if(result!=VK_SUCCESS)return;
    const auto& clock=dev->host.timer;
    for(unsigned i=0;i<timer.count;++i){
        const double ms=double((ticks[2*i+1]-ticks[2*i])&clock.mask)*clock.msPerTick;
        output.add(nlvk::Family::Hdr,timer.names[i],-1,ms);
    }
}

void hdrWsiStartTimer(Device* dev,HdrWsiImage& slot,bool active){
    auto& timer=slot.timer;
    timer.issuedAt=0;timer.count=0;timer.overflow=false;
    if(!active||dev->host.timer.msPerTick<=0)return;
    if(!timer.attempted){
        timer.attempted=true;
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType=VK_QUERY_TYPE_TIMESTAMP;info.queryCount=2*HdrWsiTimer::Capacity;
        if(dev->CreateQueryPool(dev->handle,&info,nullptr,&timer.pool)!=VK_SUCCESS)timer.pool=VK_NULL_HANDLE;
    }
    if(!timer.pool)return;
    dev->CmdResetQueryPool(slot.command,timer.pool,0,2*HdrWsiTimer::Capacity);
    timer.issuedAt=GetTickCount64();
}

VkResult hdrWsiRecord(Device* dev,HdrWsiImage& slot,float peak,uint64_t generation,nlvk::PresentTiming& timing,
                      const HdrCalibrationBatch* calibration){
    const VkDevice h=dev->handle;
    const VkCommandBuffer cb=slot.command;
    const bool active=NorthlightPerformance::store().active();
    if(slot.submitted){
        timing.next(nlvk::PresentTiming::Fences);
        const VkResult waited=dev->WaitForFences(h,1,&slot.fence,VK_TRUE,UINT64_MAX);
        timing.next(nlvk::PresentTiming::Record);
        if(waited!=VK_SUCCESS)return waited;
        slot.submitted=false;
        if(active)hdrWsiHarvest(dev,slot.timer);
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult result=dev->ResetCommandBuffer(cb,0);
    if(result==VK_SUCCESS)result=dev->BeginCommandBuffer(cb,&begin);
    if(result!=VK_SUCCESS)return result;
    hdrWsiStartTimer(dev,slot,active);
    VkImageMemoryBarrier barriers[2]{};
    for(auto& barrier:barriers){
        barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    }
    auto& proxy=barriers[0];
    auto& display=barriers[1];
    proxy.image=slot.proxy.image;
    proxy.oldLayout=VK_IMAGE_LAYOUT_GENERAL;
    proxy.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    proxy.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
    proxy.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    display.image=slot.frame.world.colorImage;
    display.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    display.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    display.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    constexpr VkPipelineStageFlags stages=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,stages,0,0,nullptr,0,nullptr,2,barriers);
    {
        EffectCpuScope cpu(dev,active);
        const nlvk::CpuFamilyScope family(nlvk::Family::Hdr,"HDR presentation preparation");
        if(!recordHdrOutput(dev,cb,slot.frame,slot.proxy,peak,generation,calibration))return VK_ERROR_INITIALIZATION_FAILED;
    }
    proxy.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    proxy.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    proxy.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
    proxy.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    display.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    display.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    display.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    display.dstAccessMask=0;
    dev->CmdPipelineBarrier(cb,stages,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,2,barriers);
    return dev->EndCommandBuffer(cb);
}

bool hdrWsiGraphicsQueue(Device* dev,VkQueue queue){
    if(!dev->overlay)return false;
    std::lock_guard<std::mutex> guard(dev->overlay->lock);
    const auto q=dev->overlay->queueFamily.find(queue);
    return q!=dev->overlay->queueFamily.end()&&q->second==dev->hdrWsi.family;
}

// The FP16 pair is shared by world producers and presentation. Order both
// successive writers and the reader when the client changes graphics queues.
// Caller owns an HdrWsiTurn through successful submission and publication.
VkResult hdrWsiWait(Device* dev,VkQueue queue){
    auto& wsi=dev->hdrWsi;
    const auto semaphore=wsi.timeline.load();
    if(!semaphore||!wsi.lastUse||wsi.lastQueue==queue)return VK_SUCCESS;
    if(!hdrWsiGraphicsQueue(dev,queue))return VK_ERROR_INITIALIZATION_FAILED;
    const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline.waitSemaphoreValueCount=1;
    timeline.pWaitSemaphoreValues=&wsi.lastUse;
    VkSubmitInfo wait{VK_STRUCTURE_TYPE_SUBMIT_INFO,&timeline};
    wait.waitSemaphoreCount=1;
    wait.pWaitSemaphores=&semaphore;
    wait.pWaitDstStageMask=&stage;
    return dev->QueueSubmit(queue,1,&wait,VK_NULL_HANDLE);
}

// A batch error can belong to a different swapchain. A driver that aborts
// without writing an entry must not expose an old result from the caller.
VkResult presentOutcome(const VkPresentInfoKHR& batch,uint32_t index,VkResult aggregate){
    if(batch.swapchainCount<=1||!batch.pResults||batch.pResults[index]==VK_RESULT_MAX_ENUM)return aggregate;
    return batch.pResults[index];
}

template<class Send,class Shown>
VkResult presentBatch(const VkPresentInfoKHR& info,Send send,Shown shown){
    VkPresentInfoKHR batch=info;
    VkResult local[4];
    std::unique_ptr<VkResult[]> extra;
    if(info.swapchainCount>1){
        if(info.swapchainCount>4){
            extra.reset(new(std::nothrow) VkResult[info.swapchainCount]);
            if(!extra)return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        batch.pResults=extra?extra.get():local;
        std::fill_n(batch.pResults,info.swapchainCount,VK_RESULT_MAX_ENUM);
    }
    const VkResult result=send(&batch);
    for(uint32_t i=0;i<info.swapchainCount;++i){
        const VkResult presented=presentOutcome(batch,i,result);
        if(info.swapchainCount>1&&info.pResults)info.pResults[i]=presented;
        if(presented==VK_SUCCESS||presented==VK_SUBOPTIMAL_KHR)shown(info.pSwapchains[i],presented);
    }
    return result;
}

VkResult hdrWsiPresent(Device* dev,VkQueue queue,const VkPresentInfoKHR* info,nlvk::PresentTiming& timing,
                       const HdrCalibrationBatch* calibration){
    auto& wsi=dev->hdrWsi;
    const auto send=[&](const VkPresentInfoKHR* batch){
        timing.next(nlvk::PresentTiming::Driver);
        const auto result=dev->QueuePresentKHR(queue,batch);
        timing.next(nlvk::PresentTiming::Other);
        return result;
    };
    if(!wsi.hasProxies)return send(info);
    timing.next(nlvk::PresentTiming::Order);
    HdrWsiTurn order(wsi,true);
    timing.next(nlvk::PresentTiming::Other);
    VkPresentInfoKHR present=*info;
    uint64_t generation=0;
    uint32_t current=0;
    const auto abortBatch=[&](VkResult result){
        if(info->pResults)std::fill_n(info->pResults,info->swapchainCount,result);
        if(generation)stockHdrPresentEnded(dev,result,generation);
        return result;
    };
    VkPipelineStageFlags local[4];
    std::unique_ptr<VkPipelineStageFlags[]> extra;
    VkPipelineStageFlags* waits=nullptr;
    for(uint32_t i=0;i<info->swapchainCount;++i){
        HdrWsiSwap* swap=nullptr;
        {
            std::lock_guard<std::mutex> guard(dev->presentationLock);
            // A failed conversion aborts the whole batch, even when it
            // precedes the current chain. Retired-only batches own no EV.
            if(!i&&wsi.current){
                for(uint32_t j=0;j<info->swapchainCount;++j)if(info->pSwapchains[j]==wsi.current){
                    generation=wsi.generation.load();current=j;break;
                }
            }
            const auto it=wsi.swaps.find(info->pSwapchains[i]);
            if(it==wsi.swaps.end())continue;
            // The application externally synchronizes the swapchain and queue.
            swap=it->second.get();
        }
        // Allocate before the first conversion consumes any waits. Each
        // following conversion waits on one semaphore, even if the first
        // had no waits. Batches without a proxy need no storage.
        if(!waits){
            const uint32_t count=present.waitSemaphoreCount?present.waitSemaphoreCount:1;
            if(count>std::size(local)){
                extra.reset(new(std::nothrow) VkPipelineStageFlags[count]);
                if(!extra)return abortBatch(VK_ERROR_OUT_OF_HOST_MEMORY);
            }
            waits=extra?extra.get():local;
            std::fill_n(waits,count,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
        const auto index=info->pImageIndices[i];
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount=present.waitSemaphoreCount;
        submit.pWaitSemaphores=present.pWaitSemaphores;
        submit.pWaitDstStageMask=waits;
        VkResult result=VK_ERROR_INITIALIZATION_FAILED;
        if(hdrWsiGraphicsQueue(dev,queue)&&index<swap->images.size()){
            auto& slot=swap->images[index];
            timing.next(nlvk::PresentTiming::Order);
            result=hdrWsiWait(dev,queue);
            if(result==VK_SUCCESS){
                timing.next(nlvk::PresentTiming::Record);
                result=hdrWsiRecord(dev,slot,swap->peak,swap->generation,timing,
                                    calibration&&calibration->chain==info->pSwapchains[i]?calibration:nullptr);
            }
            timing.next(nlvk::PresentTiming::Other);
            if(result==VK_SUCCESS)result=dev->ResetFences(dev->handle,1,&slot.fence);
            if(result==VK_SUCCESS){
                const VkSemaphore signals[]={slot.done,wsi.timeline.load()};
                const uint64_t values[]={0,wsi.lastUse+1};
                VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
                submit.commandBufferCount=1;
                submit.pCommandBuffers=&slot.command;
                submit.signalSemaphoreCount=signals[1]?2:1;
                submit.pSignalSemaphores=signals;
                if(signals[1]){
                    timeline.signalSemaphoreValueCount=2;
                    timeline.pSignalSemaphoreValues=values;
                    submit.pNext=&timeline;
                }
                timing.next(nlvk::PresentTiming::Submit);
                result=dev->QueueSubmit(queue,1,&submit,slot.fence);
                timing.next(nlvk::PresentTiming::Other);
                if(result==VK_SUCCESS&&signals[1]){
                    wsi.lastQueue=queue;
                    wsi.lastUse=values[1];
                }
            }
            if(result==VK_SUCCESS){
                slot.submitted=true;
                present.waitSemaphoreCount=1;
                present.pWaitSemaphores=&slot.done;
                continue;
            }
        }
        // Never show an unconverted image. Consume the incoming wait as a
        // failed present would and let the client rebuild an SDR swapchain.
        logf("HDR WSI conversion failed (result %d), requesting SDR recreation",int(result));
        wsi.failed=true;
        if(result!=VK_ERROR_DEVICE_LOST){
            submit.pNext=nullptr;
            submit.commandBufferCount=submit.signalSemaphoreCount=0;
            submit.pCommandBuffers=nullptr;
            submit.pSignalSemaphores=nullptr;
            timing.next(nlvk::PresentTiming::Submit);
            const VkResult consumed=dev->QueueSubmit(queue,1,&submit,VK_NULL_HANDLE);
            timing.next(nlvk::PresentTiming::Other);
            result=consumed==VK_SUCCESS?VK_ERROR_OUT_OF_DATE_KHR:consumed;
        }
        return abortBatch(result);
    }
    const VkResult result=send(&present);
    if(generation)stockHdrPresentEnded(dev,presentOutcome(present,current,result),generation);
    return result;
}
