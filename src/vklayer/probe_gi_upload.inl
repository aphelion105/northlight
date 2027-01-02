// Waits for an in-flight pack job and drops its result (the atlas is about to be freed). Render thread.
void probeGiPackWait(nlvk::ProbeGi& gi){
    auto& pack=gi.pack;
    if(!pack.inFlight)return;
    std::unique_lock<std::mutex> lock(pack.mutex);
    pack.finished.wait(lock,[&]{return pack.done;});
    pack.done=false;pack.inFlight=false;
    pack.result=nlvk::ProbeGi::Packed{};
}

void probeGiFreeImages(Device* dev,nlvk::ProbeGi::AtlasImages& a){
    const auto vk=dev->handle;
    const auto free=[&](nlvk::ProbeGi::Image& image){
        if(image.view)dev->DestroyImageView(vk,image.view,nullptr);
        if(image.image)dev->DestroyImage(vk,image.image,nullptr);
        if(image.memory)dev->FreeMemory(vk,image.memory,nullptr);
        if(image.mapped)dev->UnmapMemory(vk,image.stagingMemory);
        if(image.staging)dev->DestroyBuffer(vk,image.staging,nullptr);
        if(image.stagingMemory)dev->FreeMemory(vk,image.stagingMemory,nullptr);
        image=nlvk::ProbeGi::Image{};
    };
    for(auto& image:a.channel)free(image);
    free(a.previous);free(a.local);free(a.detail);
    if(a.uploaded)dev->DestroyEvent(vk,a.uploaded,nullptr);
    a.uploaded=VK_NULL_HANDLE;a.writer=VK_NULL_HANDLE;
}

void probeGiFree(Device* dev){
    probeGiPackWait(dev->probeGi);
    auto& a=dev->probeGi.atlas;
    probeGiFreeImages(dev,a);
    if(a.retired)probeGiFreeImages(dev,*a.retired);
    a=nlvk::ProbeGi::Atlas3{};
}

// The CPU half of an upload: picks the texels (a patch of the changed probes, else the whole grid) and writes them to the staging
// buffers. The worker owns staging and CPU mirrors, never the publication used for drawing.
void probeGiPack(nlvk::ProbeGi& gi,nlvk::ProbeGi::Packed& job){
    using namespace NorthlightGI;
    using GI=nlvk::ProbeGi;
    using Atlas=GI::Atlas;
    auto& a=gi.atlas;
    const auto& snapshot=*job.snapshot;
    const float now=job.now;
    const unsigned n=probeLayout().atlas;
    job.outcome=GI::Packed::Outcome::Skipped;
    const auto packStart=nlvk::FramePacing::nowNs();
    const std::string& map=snapshot.map;
    const Atlas& fine=snapshot.atlas;
    // A detail-only retry joins the already published coarse and fine banks.
    const bool sameSerial=job.sameMap&&job.serial==job.baseSerial;
    const ProbeAtlasDelta unchanged;
    const auto& delta=sameSerial?unchanged:snapshot.delta;
    const bool patch=sameSerial||(job.sameMap&&delta.matches(job.baseSerial));
    if(fine.size()!=probeLayout().atlasSize()||(snapshot.coarse&&snapshot.coarse->size()!=fine.size()))return;
    job.changeDetail=a.detailAvailable&&snapshot.detail&&(!patch||!a.detailReady||a.uploadedDetail.lock()!=snapshot.detail);
    if(patch&&delta.empty()&&!delta.visibility&&!job.changeDetail){
        a.uploadedCoarse=snapshot.coarse;
        job.outcome=GI::Packed::Outcome::Unchanged;
        return;
    }
    // A discarded pack may be the last writer of both mirrors even on a
    // quick return to the same map. Only a published base can seed a fade.
    // Keep vector capacity, and allocate the new slots on the worker.
    if(!job.sameMap){
        // Publish by swap. The recorder cannot allocate once copies refer to staging.
        job.newMap=map;
        a.activation.reset(0);a.coarseActivation.reset(0);
        a.blend.reset(0);a.coarseBlend.reset(0);
        a.localMirror.reset();a.uploadedCoarse.reset();
    }
    const bool checkLocal=!patch||delta.visibility;
    const auto* visibilitySlots=patch?delta.sparseVisibility(fine.size()):nullptr;
    const Atlas empty(snapshot.coarse||!checkLocal||visibilitySlots?0:fine.size());
    const Atlas& coarse=snapshot.coarse?*snapshot.coarse:empty;
    if(checkLocal&&!a.localMirror.prepare(fine.size()*GI::Layers))return;

    const bool sameCoarse=job.sameMap&&snapshot.coarse&&a.uploadedCoarse.lock()==snapshot.coarse&&
        !a.coarseBlend.currentDirty()&&!a.coarseBlend.previousDirty();
    a.activation.begin(map);a.coarseActivation.begin(map);a.blend.begin(map);a.coarseBlend.begin(map);
    const NorthlightProbeUpload::Layer layers[]={{fine,a.blend,a.activation},{coarse,a.coarseBlend,a.coarseActivation}};
    layers[0].publish(0,now,patch?&delta:nullptr);
    if(!sameCoarse)layers[1].publish(1,now,patch?&delta:nullptr);
    const bool current=a.blend.currentDirty()||a.coarseBlend.currentDirty();
    const bool history=a.blend.previousDirty()||a.coarseBlend.previousDirty();
    unsigned count=0;
    using Rect=NorthlightProbeUpload::DirtyRect;
    using Rows=NorthlightProbeUpload::PatchRows;
    const auto schedule=[&](GI::Image& image,Rect area,unsigned stride,const Rows* rows=nullptr){
        if(!area.right)return;
        job.images[count]=&image;
        auto& copies=gi.pack.copies[count++];
        // Keep one command per image. Fold dense or fragmented changes back
        // into one copy of the bounding rectangle, including untouched gaps.
        const bool split=rows&&!rows->overflow()&&rows->count>1&&rows->texels*2<=area.texels();
        copies.count=split?rows->count:1;
        for(unsigned j=0;j<copies.count;++j){
            const auto& r=split?rows->row[j]:area;
            auto& copy=copies.regions[j];
            copy.bufferOffset=(VkDeviceSize(r.top)*image.width+r.left)*stride;
            copy.bufferRowLength=image.width;
            copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageOffset={int32_t(r.left),int32_t(r.top),0};
            copy.imageExtent={r.width(),r.bottom-r.top,1};
        }
    };
    for(unsigned i=0;i<=GI::Channels;++i){
        if(patch&&!NorthlightProbeUpload::needsPatch(i,delta,current,history))continue;
        auto& image=i==GI::Channels?a.previous:a.channel[i];
        const size_t pitch=size_t(image.width)*16;
        Rect area{image.width,image.height,0,0};
        Rows rows;
        const unsigned planes=NorthlightProbeUpload::planes(i);
        for(unsigned level=0;level<GI::Layers;++level){
            if(!patch){
                layers[level].pack(i,image.mapped+level*(image.height/GI::Layers)*pitch,pitch,n,now);
                area={0,0,image.width,image.height};
            }else layers[level].patch(i,level,n,now,delta,[&](unsigned x,unsigned y,const float* value){
                std::memcpy(image.mapped+y*pitch+x*16,value,16);
                area.include(x,y);
                rows.add(x,y,1,planes);
            });
        }
        schedule(image,area,16,&rows);
    }
    if(checkLocal){
        Rect area{};
        Rows rows;
        if(visibilitySlots||a.localMirror.changed(fine,coarse))
            area=a.localMirror.write(a.local.mapped,size_t(a.local.width)*8,n,fine,GI::Layers,coarse,visibilitySlots,
                                     visibilitySlots?&rows:nullptr);
        if(!patch)area={0,0,a.local.width,a.local.height};
        schedule(a.local,area,8,&rows);
    }
    if(job.changeDetail){
        std::memcpy(a.detail.mapped,snapshot.detail->pixels.data(),DetailProbeVolume::Bytes);
        schedule(a.detail,{0,0,a.detail.width,a.detail.height},sizeof(DetailProbeVolume::Texel));
    }
    for(const auto& layer:layers)layer.complete();
    a.uploadedCoarse=snapshot.coarse;
    {
        const double packMs=double(nlvk::FramePacing::nowNs()-packStart)/1e6;
        if((!patch||packMs>=1.0)&&NorthlightDiagnostics::enabled())
            logf("LOCALPROBEGI upload %s in %.2f ms serial=%llu uploaded=%llu images=%u complete=%d%s",patch?"patch":"full repack",packMs,
                 (unsigned long long)job.serial,(unsigned long long)job.baseSerial,count,int(snapshot.complete),
                 patch?"":!job.baseSerial?" (no atlas uploaded yet)":!job.sameMap?" (map changed)":" (patch base lost: serial gap)");
    }
    job.patch=patch;job.count=count;
    job.outcome=count?GI::Packed::Outcome::Copy:GI::Packed::Outcome::Unchanged;
}

void probeGiPackLoop(nlvk::ProbeGi* gi){
    auto& pack=gi->pack;
    for(;;){
        nlvk::ProbeGi::Packed job;
        {
            std::unique_lock<std::mutex> lock(pack.mutex);
            pack.wake.wait(lock,[&]{return pack.stopping||pack.queued;});
            if(pack.stopping)return;
            job=std::move(pack.job);pack.queued=false;
        }
        try{probeGiPack(*gi,job);}
        catch(const std::exception& error){job.outcome=nlvk::ProbeGi::Packed::Outcome::Skipped;logf("LOCALPROBEGI pack failed: %s",error.what());}
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            pack.result=std::move(job);pack.done=true;
        }
        pack.finished.notify_all();
    }
}

// Render thread: the publication with `tag` is what this frame draws from.
void probeGiArrived(nlvk::ProbeGi& gi,const nlvk::ProbeArrivalTag& tag){
    using Arrival=nlvk::ProbeArrival;
    const uint64_t previous=gi.arrival.id;
    const unsigned events=gi.arrival.consume(tag);
    if(!events)return;
    if(events&Arrival::Abandoned)logf("LOCALPROBEGI arrival request=%llu superseded before complete lighting",(unsigned long long)previous);
    const double ms=double(nlvk::FramePacing::nowNs()-tag.startNs)/1e6;
    const unsigned long long frames=uint64_t(presents.load(std::memory_order_relaxed))-tag.startFrame;
    const auto log=[&](const char* what){
        logf("LOCALPROBEGI arrival request=%llu %s lighting after %.1f ms, %llu frames",(unsigned long long)tag.id,what,ms,frames);
    };
    if(events&Arrival::First)log("first");
    if(events&Arrival::Complete)log("complete");
    if(events&Arrival::Distant)log("distant");
}

// Allocates the atlas once (the layout is fixed) and, when the solver published something new, writes it to the staging buffers and
// records the copies. True when the textures hold a published atlas that WorldGI and the lighting entries can sample.
bool probeGiUpload(Device* dev,VkCommandBuffer cb,const std::shared_ptr<const nlvk::ProbeGi::Snapshot>& latest,uint64_t latestSerial,float now){
    using namespace NorthlightGI;
    using GI=nlvk::ProbeGi;
    auto& pack=dev->probeGi.pack;
    auto& a=dev->probeGi.atlas;
    const unsigned n=probeLayout().atlas;
    auto& published=a.publication;
    // The layout is fixed before worker creation. Never free a live atlas on a read path.
    if(a.n&&a.n!=n)return false;
    const auto invalidate=[&]{
        published={};a.detailReady=false;a.uploadedDetail.reset();a.traced={};
    };
    if(published.pending){
        // A reset writer cannot execute again. Its signal still proves a
        // completed transfer. An unsignalled recording leaves no patch base.
        const auto retire=[&](GI::AtlasImages& images){
            const auto state=dev->GetEventStatus(dev->handle,images.uploaded);
            if(state==VK_EVENT_SET||(state==VK_EVENT_RESET&&!images.writer)){
                dev->DestroyEvent(dev->handle,images.uploaded,nullptr);
                images.uploaded=VK_NULL_HANDLE;images.writer=VK_NULL_HANDLE;
            }
            return state;
        };
        const auto state=retire(a);
        if(!a.uploaded){
            if(state==VK_EVENT_SET){published.pending=false;a.traced.uploaded=a.traced.gpuRays!=0;}
            else invalidate();
        }else{
            if(unsigned(presents.load(std::memory_order_relaxed))-unsigned(published.pendingSince)<=300)
                return published.submitted&&published.matches(latest->map);
            // A late submission could still read staging and overwrite the old images.
            // A retired signal releases storage only. Always repack from scratch.
            if(a.retired){
                if(a.retired->n!=n)return false;
                retire(*a.retired);
                if(a.retired->uploaded)return false;
            }else a.retired.emplace();
            std::swap(*a.retired,static_cast<GI::AtlasImages&>(a));
            invalidate();
        }
    }
    if(!a.n){
        bool ok=true;
        for(unsigned i=0;ok&&i<GI::Channels;++i){const auto size=probeChannelSize(n,i,GI::Layers);ok=probeGiImage(dev,a.channel[i],size.width,size.height,VK_FORMAT_R32G32B32A32_SFLOAT,16);}
        const auto previous=probePreviousSize(n,GI::Layers);
        const auto local=LocalProbeVisibility::atlas(n,GI::Layers);
        ok=ok&&probeGiImage(dev,a.previous,previous.width,previous.height,VK_FORMAT_R32G32B32A32_SFLOAT,16)&&
              probeGiImage(dev,a.local,local.width,local.height,VK_FORMAT_R16G16B16A16_SFLOAT,8);
        if(!ok){probeGiFreeImages(dev,a);logf("LOCALPROBEGI atlas allocation failed n=%u",n);return false;}
        a.n=n;
        logf("LOCALPROBEGI atlas n=%u cascades=%u channels=%ux%u previous=%ux%u local=%ux%u",n,GI::Layers,
             a.channel[0].width,a.channel[0].height,a.previous.width,a.previous.height,a.local.width,a.local.height);
    }
    const bool sameMap=published.matches(latest->map);
    GI::Packed job;
    if(pack.inFlight){
        bool finished=false;
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            if(pack.done){job=std::move(pack.result);pack.done=false;finished=true;}
        }
        if(!finished)return sameMap;
        pack.inFlight=false;
    }else{
        // Allocate the optional image only once a solver has supplied it.
        // Keep the base atlas available and rate-limit retries under pressure.
        if(latest->detail&&!a.detailAvailable){
            const auto frame=unsigned(presents.load(std::memory_order_relaxed));
            if(!a.detailFailure||frame-*a.detailFailure>=30){
                a.detailAvailable=probeGiImage(dev,a.detail,DetailProbeVolume::Width,DetailProbeVolume::Height,
                                               VK_FORMAT_R16G16B16A16_SFLOAT,sizeof(DetailProbeVolume::Texel));
                if(!a.detailAvailable)a.detailFailure=frame;
            }
        }
        const bool needDetail=latest->detail&&a.detailAvailable&&!a.detailReady;
        if(sameMap&&latestSerial==published.serial&&!needDetail)return true;
#ifndef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        // Launch before allocating the completion event or handing over a job.
        if(!pack.thread.joinable()){
            try{pack.thread=probeGiPackThread(probeGiPackLoop,&dev->probeGi);}
            catch(const std::exception&){return sameMap;}
        }
#endif
        // Without a completion signal we cannot safely rewrite staging on the next publish.
        const VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        VkEvent completion=VK_NULL_HANDLE;
        if(dev->CreateEvent(dev->handle,&event,nullptr,&completion)!=VK_SUCCESS)return sameMap;
        a.uploaded=completion;
        job.snapshot=latest;job.serial=latestSerial;job.now=now;
        job.sameMap=sameMap;job.baseSerial=published.serial;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        // Probes fade in over 0.45 s from their first upload; backdate the fixture upload instead of sleeping 550 ms.
        if(const auto* scene=getenv("NORTHLIGHT_TEST_HAZE_SCENE");scene&&!std::strcmp(scene,"local-probe-gi")&&!dev->probeGi.faded){
            dev->probeGi.faded=true;
            job.now=now-0.55f;
        }
        probeGiPack(dev->probeGi,job);   // the fixture renders a handful of frames: pack inline so they see the upload
#else
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            pack.job=std::move(job);pack.queued=true;
        }
        pack.inFlight=true;
        pack.wake.notify_one();
        return sameMap;
#endif
    }
    // A finished job: nothing to copy, or the copies of its staging writes.
    const auto discard=[&]{dev->DestroyEvent(dev->handle,a.uploaded,nullptr);a.uploaded=VK_NULL_HANDLE;};
    if(job.outcome==GI::Packed::Outcome::Skipped||job.snapshot->map!=latest->map){
        // The worker may have changed the CPU mirrors without recording the corresponding copies.
        discard();invalidate();return false;
    }
    if(!job.snapshot->detail){a.detailReady=false;a.uploadedDetail.reset();}
    if(job.outcome==GI::Packed::Outcome::Unchanged){
        discard();
        published.serial=job.serial;published.origin=job.snapshot->origin;
        probeGiArrived(dev->probeGi,job.snapshot->measure);
        return true;
    }
    const auto& snapshot=*job.snapshot;
    const std::string& map=snapshot.map;
    HostStage timing(dev,cb,"probe atlas upload",nlvk::Family::Gi);
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT,fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkImageMemoryBarrier barriers[GI::Channels+3]{};
    for(unsigned i=0;i<job.count;++i){
        auto& b=barriers[i];
        b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout=job.patch&&job.images[i]!=&a.detail?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=job.images[i]->image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    }
    dev->CmdPipelineBarrier(cb,fragment|transfer,transfer,0,0,nullptr,0,nullptr,job.count,barriers);
    for(unsigned i=0;i<job.count;++i){
        const auto& copies=pack.copies[i];
        dev->CmdCopyBufferToImage(cb,job.images[i]->staging,job.images[i]->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 copies.count,copies.regions);
        barriers[i].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[i].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barriers[i].oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barriers[i].newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,job.count,barriers);
    dev->CmdSetEvent(cb,a.uploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    a.writer=cb;
    if(!job.sameMap)published.map.swap(job.newMap);
    published.serial=job.serial;published.origin=snapshot.origin;
    published.pending=true;published.submitted=false;published.pendingSince=presents.load(std::memory_order_relaxed);
    if(!a.traced.uploaded){a.traced=snapshot.traced;a.traced.serial=job.serial;}
    probeGiArrived(dev->probeGi,snapshot.measure);
    if(job.changeDetail){
        a.detailReady=true;a.detailWindow=snapshot.detail->window(now);a.uploadedDetail=snapshot.detail;
    }
    // A cold geometry build can trigger a publication before the first probe group.
    // Reserve the one-time activity report for an upload with usable probes.
    if(snapshot.valid&&!dev->probeGi.logged){
        dev->probeGi.logged=true;
        logf("LOCALPROBEGI active map=%s n=%u valid=%u complete=%d coarse=%d threads=%u",map.c_str(),n,snapshot.valid,int(snapshot.complete),
             int(snapshot.coarse!=nullptr),dev->probeGi.submitted.threads);
    }
    return true;
}
