// Bounded diagnostic for the pre-interface colour in the Ratchet fixture.
void stockUiOpen(Device* dev,VkCommandBuffer cb,const VkRenderPassBeginInfo* begin,VkSubpassContents contents){
    if(!dev->stockUiArmed.load(std::memory_order_relaxed)||begin->pNext||contents!=VK_SUBPASS_CONTENTS_INLINE||
       !waterResumePass(dev,begin->renderPass))return;
    std::lock_guard<std::mutex> guard(passLock);
    const auto pass=dev->openPasses.find(cb);
    if(pass!=dev->openPasses.end())pass->second.stockUiPrefix=0;
}

bool stockUiCapture(Device* dev,VkCommandBuffer cb,const OpenPass& pass,bool closed){
    HostWorld world;
    if(!hostWorld(dev,pass,world)||!world.transferColor||world.colorFormat!=VK_FORMAT_B8G8R8A8_UNORM||
       world.area.offset.x||world.area.offset.y||world.area.extent.width!=world.key.w||world.area.extent.height!=world.key.h)
        return false;
    const VkRenderPass resume=closed?VK_NULL_HANDLE:waterResumePass(dev,pass.rp);
    if(!closed&&!resume)return false;
    std::lock_guard<std::mutex> guard(aoLock);
    if(dev->aoShot.recorded||dev->aoShot.requested||!dev->stockUiArmed.exchange(false))return false;
    if(!closed)dev->CmdEndRenderPass(cb);
    recordShot(cb,dev,world,true);
    auto& shot=dev->aoShot;
    if(shot.recorded){
        logf("HDR PRE-UI recorded %ux%u owner=%llx placement=%s",world.key.w,world.key.h,hid(cb),
             closed?"after-stock-overlay":"before-interface");
    }
    if(!closed){
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=resume;begin.framebuffer=pass.fb;begin.renderArea=pass.area;
        dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
    }
    return shot.recorded;
}

void stockUiDraw(Device* dev,VkCommandBuffer cb,bool indirect){
    if(!dev->stockUiArmed.load(std::memory_order_relaxed)||boundCb!=cb)return;
    constexpr char bloom[]="unmatched:da3db100baebab30/7456 | pixel:FFXGlow:0";
    constexpr char world[]="unmatched:c1ce60ed33fde1cc/3268 | unmatched:c1f20c09fc4103a2/1772";
    constexpr char ui[]="unmatched:ed0784ceae796757/2504 | unmatched:80733a6915c00a1f/4524";
    OpenPass owned;
    {
        std::scoped_lock guard(passLock,objectLock);
        const auto open=dev->openPasses.find(cb);
        if(open==dev->openPasses.end()||open->second.stockUiPrefix<0)return;
        const auto pipeline=dev->pipelines.find(boundGraphicsPipeline);
        if(pipeline==dev->pipelines.end())return;
        const auto& label=pipeline->second;
        auto& current=open->second;
        if(current.stockUiPrefix==0&&!indirect&&label.compare(0,sizeof bloom-1,bloom)==0)current.stockUiPrefix=1;
        else if(current.stockUiPrefix==1&&indirect&&label==world)current.stockUiPrefix=2;
        else{
            if(current.stockUiPrefix==2&&!indirect&&label==ui&&stockUiStudyMode()==1)owned=current;
            current.stockUiPrefix=-1;
        }
    }
    if(owned.rp)stockUiCapture(dev,cb,owned,false);
}

void stockUiClosed(Device* dev,VkCommandBuffer cb){
    const auto mode=stockUiStudyMode();
    if(!mode)return;
    OpenPass owned;
    {
        std::lock_guard<std::mutex> guard(passLock);
        const auto open=dev->openPasses.find(cb);
        if(open==dev->openPasses.end())return;
        owned=open->second;
    }
    if(mode==2&&owned.stockUiPrefix==2&&dev->stockUiArmed.load(std::memory_order_relaxed))stockUiCapture(dev,cb,owned,true);
    std::lock_guard<std::mutex> guard(aoLock);
    auto& shot=dev->aoShot;
    if(!shot.stockUi||shot.stockUiAfter||shot.stockUiOwner!=cb)return;
    HostWorld world;
    if(!hostWorld(dev,owned,world)||world.colorImage!=shot.stockUiColour||world.key.w!=shot.w||world.key.h!=shot.h)return;
    copyShot(cb,dev,world,shot.buffer,VkDeviceSize(shot.w)*shot.h*4);
    shot.stockUiAfter=true;
    logf("HDR POST-UI recorded %ux%u owner=%llx",shot.w,shot.h,hid(cb));
}

template<class Contains> void stockUiSubmit(Device* dev,Contains contains){
    if(!stockUiStudyMode())return;
    std::lock_guard<std::mutex> guard(aoLock);
    auto& shot=dev->aoShot;
    if(shot.stockUi&&shot.recorded&&shot.stockUiAfter&&!shot.stockUiSubmitted&&contains(shot.stockUiOwner)){
        shot.stockUiSubmitted=true;
        logf("HDR PRE-UI submitted owner=%llx",hid(shot.stockUiOwner));
    }
}
