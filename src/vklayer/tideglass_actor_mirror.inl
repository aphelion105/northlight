#include "tideglass_submerged_actors_frag.h"

struct TideglassActorMirrorFrame {
    const HostTarget *colour=nullptr,*depth=nullptr;
    float height=0;
    unsigned draws=0,indirect=0;
};

// ReflectionResolution can change while the game runs. A frame keeps one target per size, because its cached
// descriptor sets and framebuffers still name the old views. They are all freed with the frame. Under hostLock.
const HostTarget* actorMirrorTarget(Device* dev,HostFrame& frame,const char* name,uint32_t width,uint32_t height,VkFormat format,
                                    VkImageUsageFlags usage,VkImageAspectFlags aspect){
    for(const auto& [key,target]:frame.targets)
        if(!std::strcmp(key,name)&&target.w==width&&target.h==height)return &target;
    HostTarget target{};
    if(!hostImage(dev,width,height,format,target,usage|VK_IMAGE_USAGE_SAMPLED_BIT,1,aspect)){
        logf("EFFECTHOST target %s %ux%u format=%d failed",name,width,height,int(format));
        hostFreeImage(dev,target);return nullptr;
    }
    frame.targets.emplace_back(name,target);
    return &frame.targets.back().second;
}

// Draws the opaque actors of this world pass through `matrix` into a colour and depth pair of their own.
TideglassActorMirrorFrame drawTideglassActors(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                                              const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,const float (&matrix)[4][4],
                                              const char* stage,const char* colourName,const char* depthName,
                                              uint32_t width,uint32_t height,const VkViewport* viewport){
    const HostTarget *colour=nullptr,*depth=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        colour=actorMirrorTarget(dev,frame,colourName,width,height,VK_FORMAT_B8G8R8A8_UNORM,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
        depth=actorMirrorTarget(dev,frame,depthName,width,height,VK_FORMAT_D32_SFLOAT,
                                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
        if(!colour||!depth||!actorReplaySet(dev,frame))return {};
        framebuffer=hostFramebuffer(dev,frame,dev->actorSun.mirrorPass,{depth->view,colour->view},width,height);
    }
    if(!framebuffer)return {};
    const auto draws=replayActorProjection(dev,cb,frame,world,state,variants,dev->actorSun.mirrorPass,
                                           framebuffer,width,height,matrix,true,stage,nlvk::Family::Tideglass,viewport);
    return {colour,depth,0,draws.direct,draws.indirect};
}

// Produces a pair of sampled attachments in the current world recording. The
// caller supplies the verified plane so no previous frame's water height can
// be used after a map or camera change.
TideglassActorMirrorFrame drawTideglassActorMirror(Device* dev,VkCommandBuffer cb,HostFrame& frame,
                                                  const OpenPass& world,const nlvk::FrameState& state,
                                                  float height,uint32_t width,uint32_t heightPixels,const VkViewport* viewport=nullptr){
    float matrix[4][4];
    if(!dev->actorSun.mirror||!dev->actorSun.mirrorPass||!frame.regs||!state.hazeInputs||!width||!heightPixels||
       !nlvk::tideglassActorMirrorMatrix(state,height,matrix))return {};
    auto actors=drawTideglassActors(dev,cb,frame,world,state,dev->actorSun.mirrorVariants,matrix,"Tideglass actor mirror",
                                    "Tideglass reflected actor colour","Tideglass reflected actor depth",width,heightPixels,viewport);
    if(!actors.draws&&!actors.indirect)return {};
    record(cb,fmt("NORTHLIGHT_TIDEGLASS_ACTOR_MIRROR_PASS direct=%u indirect=%u",actors.draws,actors.indirect));
    actors.height=height;
    return actors;
}

// The scene before the liquids plus every opaque actor. The client can draw actors after the liquid, whose depth then hides
// what stands below the surface. Keeps the given images when there are no actors to add.
bool drawTideglassSubmergedActors(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                                  const VkViewport& viewport,const HostTarget*& color,const HostTarget*& depth){
    const auto& p=state.projection;
    if(!dev->actorSun.mirror||!dev->actorSun.mirrorPass||!frame.regs||!state.hazeInputs)return false;
    const float a=p.farZ/(p.farZ-p.nearZ);
    // The replay hands over clip x, clip y, view depth and 1.
    const float matrix[4][4]={{1,0,0,0},{0,1,0,0},{0,0,a,1},{0,0,-p.nearZ*a,0}};
    const uint32_t w=frame.world.key.w,h=frame.world.key.h;
    const auto actors=drawTideglassActors(dev,cb,frame,world,state,dev->actorSun.viewVariants,matrix,"Tideglass submerged actors",
                                          "Tideglass submerged actor colour","Tideglass submerged actor depth",w,h,&viewport);
    if(!actors.draws&&!actors.indirect)return false;
    HostPass merge;
    merge.name="Tideglass actors before liquid";merge.code=tideglass_submerged_actors_frag_spv;
    merge.bytes=sizeof tideglass_submerged_actors_frag_spv;
    const HostTarget *mergedColor,*mergedDepth;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        mergedColor=hostTarget(dev,frame,"Tideglass actors before liquid colour",w,h,color->format);
        mergedDepth=hostTarget(dev,frame,"Tideglass actors before liquid depth",w,h,VK_FORMAT_R32_SFLOAT);
    }
    if(!mergedColor||!mergedDepth)return false;
    merge.target=mergedColor;merge.more[0]=mergedDepth;
    merge.textures[0]={color->view};merge.textures[1]={depth->view};
    merge.textures[2]={actors.colour->view};
    merge.textures[3]={actors.depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,merge,nlvk::Family::Tideglass))return false;
    color=mergedColor;depth=mergedDepth;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS actors below the liquid active draws=%u",actors.draws+actors.indirect);
    record(cb,"NORTHLIGHT_TIDEGLASS_SUBMERGED_ACTORS_PASS");
    return true;
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_actor_mirror_inspect_frag.h"

bool inspectTideglassActorMirror(Device* dev,VkCommandBuffer cb,const OpenPass& world,const nlvk::FrameState& state){
    if(!dev->actorSun.mirror||!std::getenv("NORTHLIGHT_TEST_ACTOR_MIRROR"))return false;
    auto* frame=hostOpen(dev,cb,world,true);
    if(!frame)return false;
    const auto snapshot=drawTideglassActorMirror(dev,cb,*frame,world,state,-2.f,frame->world.key.w,frame->world.key.h);
    if(!snapshot.draws&&!snapshot.indirect)return true;
    HostPass inspect;
    inspect.name="Tideglass actor mirror inspection";
    inspect.code=tideglass_actor_mirror_inspect_frag_spv;inspect.bytes=sizeof tideglass_actor_mirror_inspect_frag_spv;
    inspect.textures[0]={snapshot.colour->view};
    inspect.textures[1]={snapshot.depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(hostDraw(dev,cb,*frame,inspect,nlvk::Family::Tideglass))logf("TIDEGLASS actor mirror fixture direct=%u height=%.2f",snapshot.draws,snapshot.height);
    return true;
}
#endif
