struct TideglassActorMirrorFrame {
    const HostTarget *colour=nullptr,*depth=nullptr;
    float height=0;
    unsigned draws=0;
};

// Produces a pair of sampled attachments in the current world recording. The
// caller supplies the verified plane so no previous frame's water height can
// be used after a map or camera change.
TideglassActorMirrorFrame drawTideglassActorMirror(Device* dev,VkCommandBuffer cb,HostFrame& frame,
                                                  const OpenPass& world,const nlvk::FrameState& state,
                                                  float height,uint32_t width,uint32_t heightPixels,const VkViewport* viewport=nullptr){
    float matrix[4][4];
    if(!dev->actorSun.mirror||!dev->actorSun.mirrorPass||!frame.regs||!state.hazeInputs||!width||!heightPixels||
       !nlvk::tideglassActorMirrorMatrix(state,height,matrix))return {};
    const HostTarget *colour=nullptr,*depth=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        colour=hostTarget(dev,frame,"Tideglass reflected actor colour",width,heightPixels,VK_FORMAT_B8G8R8A8_UNORM);
        for(const auto& item:frame.targets)if(!std::strcmp(item.first,"Tideglass reflected actor depth"))depth=&item.second;
        if(!depth){
            frame.targets.emplace_back("Tideglass reflected actor depth",HostTarget{});
            auto& target=frame.targets.back().second;
            if(!hostImage(dev,width,heightPixels,VK_FORMAT_D32_SFLOAT,target,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,1,VK_IMAGE_ASPECT_DEPTH_BIT)){
                hostFreeImage(dev,target);return {};
            }
            depth=&target;
        }
        if(!colour||!depth->view||depth->w!=width||depth->h!=heightPixels||!actorReplaySet(dev,frame))return {};
        framebuffer=hostFramebuffer(dev,frame,dev->actorSun.mirrorPass,{depth->view,colour->view},width,heightPixels);
    }
    if(!framebuffer)return {};
    const auto draws=replayActorProjection(dev,cb,frame,world,state,dev->actorSun.mirrorVariants,dev->actorSun.mirrorPass,
                                           framebuffer,width,heightPixels,matrix,true,"Tideglass actor mirror",nlvk::Family::Tideglass,viewport).direct;
    if(!draws)return {};
    record(cb,fmt("NORTHLIGHT_TIDEGLASS_ACTOR_MIRROR_PASS direct=%u",draws));
    return {colour,depth,height,draws};
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_actor_mirror_inspect_frag.h"

bool inspectTideglassActorMirror(Device* dev,VkCommandBuffer cb,const OpenPass& world,const nlvk::FrameState& state){
    if(!dev->actorSun.mirror||!std::getenv("NORTHLIGHT_TEST_ACTOR_MIRROR"))return false;
    auto* frame=hostOpen(dev,cb,world,true);
    if(!frame)return false;
    const auto snapshot=drawTideglassActorMirror(dev,cb,*frame,world,state,-2.f,frame->world.key.w,frame->world.key.h);
    if(!snapshot.draws)return true;
    HostPass inspect;
    inspect.name="Tideglass actor mirror inspection";
    inspect.code=tideglass_actor_mirror_inspect_frag_spv;inspect.bytes=sizeof tideglass_actor_mirror_inspect_frag_spv;
    inspect.textures[0]={snapshot.colour->view};
    inspect.textures[1]={snapshot.depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(hostDraw(dev,cb,*frame,inspect,nlvk::Family::Tideglass))logf("TIDEGLASS actor mirror fixture direct=%u height=%.2f",snapshot.draws,snapshot.height);
    return true;
}
#endif
