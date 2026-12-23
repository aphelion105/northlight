// Screen-space fog temporal under fogParity: D3D9's FogTemporal (shaders/world_effects_fog_filter.hlsl, compiled for the layer by
// build_vulkan_layer.py) accumulates the half-resolution fog over frames. The previous result is reprojected through the previous
// view and accepted only where the previous frame's half-resolution view distance agrees; it is clamped to the current 3x3
// neighbourhood so a moving lamp or shaft leaves no trail.
//
// It runs on the raw fog volume, before the depth-aware blur (imported fog) or the composite (regional fog): feeding blurred fog
// into the history would compound the blur. Fog clouds get no temporal pass (a signed-off difference, see the plan).
//
// The history is per fog kind, two RGBA16F slots at the volume's size on the device (HostState::fogHistory): the world
// framebuffer alternates between swapchain images, so a HostFrame cannot hold it.

enum class FogHistoryKind : unsigned {Regional=0,Imported=1};

// Fills `rows` with the world camera rows the D3D9 world shaders read (the image, projection, depth range and inverse view).
void fogCameraRows(const HostFrame& f,const nlvk::FrameState& state,const nlvk::AoSettings& s,float (&rows)[65][4]){
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({f.world.key.w,f.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);rows[6][3]=1.f;
}

// The half-resolution view distance of this frame (`current`) and of the previous one (`previous`, null when it was not
// written the frame before). The light history produces it when lighting runs; otherwise it is drawn here with the same
// pass and slot rotation, without the lighting passes (D3D9 builds the distance whenever fog is on: frame_requirements.h).
struct FogDistance {const HostTarget *current=nullptr,*previous=nullptr;};

FogDistance fogDistanceHistory(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                               uint32_t width,uint32_t height,uint64_t frame){
    auto& history=dev->host.lightHistory;
    const bool producedThisFrame=history.distance[0].view&&history.distanceFrame[1-history.next]==frame;
    if(producedThisFrame){
        if(history.w!=width||history.h!=height)return {};   // the lighting history is at another size: never replace it mid-frame
    }else{
        if(!lightHistorySlots(dev,cb,f,width,height))return {};
        float rows[65][4]{};
        fogCameraRows(f,state,s,rows);
        HostPass pass;
        pass.name="fog world distance";pass.code=nlvk::worldDistance().code;pass.bytes=nlvk::worldDistance().bytes;
        pass.target=&history.distance[history.next];pass.rows=rows;pass.rowCount=std::size(rows);
        pass.textures[nlvk::worldlighting::distance::Depth]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        if(!hostDraw(dev,cb,f,pass,nlvk::Family::Fog))return {};
        history.distanceFrame[history.next]=frame;
        history.next=1-history.next;
        history.valid=false;   // a lighting frame after this one starts its own history over
    }
    FogDistance out{&history.distance[1-history.next]};
    if(history.distanceFrame[history.next]+1==frame)out.previous=&history.distance[history.next];
    return out;
}

// Makes the two history slots at the volume's size (a new size drops the history). False when they cannot be made.
bool fogHistorySlots(Device* dev,VkCommandBuffer cb,HostFrame& f,HostState::FogHistory& history,uint32_t width,uint32_t height){
    if(history.w==width&&history.h==height&&history.slot[0].view)return true;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        for(auto& image:history.slot){if(image.image||image.view||image.memory)history.retired.push_back(image);image=HostTarget{};}
        history.w=history.h=0;history.valid=false;
        bool made=true;
        for(auto& image:history.slot)made=made&&hostImage(dev,width,height,VK_FORMAT_R16G16B16A16_SFLOAT,image);
        if(!made){
            for(auto& image:history.slot)hostFreeImage(dev,image);
            logf("FOGTEMPORAL targets unavailable %ux%u",width,height);return false;
        }
        history.w=width;history.h=height;
    }
    bool cleared=true;
    for(auto& image:history.slot)cleared=cleared&&lightHistoryClear(dev,cb,f,image);
    if(!cleared){
        std::lock_guard<std::mutex> guard(hostLock);
        for(auto& image:history.slot){if(image.image||image.view||image.memory)history.retired.push_back(image);image=HostTarget{};}
        history.w=history.h=0;
        return false;
    }
    return true;
}

// Accumulates `volume` (the raw half-resolution fog) and returns the target holding the result, which the blur or the composite
// reads in place of `volume`. Null, with the history invalidated, when it did not run: the caller uses `volume` as before.
// `atlasDrawn`: the froxel atlas produced the volume (it has its own history; D3D9's `volumeAtlas`). The regional variant keeps
// the current alpha, where the regional volume stores the view distance.
const HostTarget* drawFogTemporal(Device* dev,VkCommandBuffer cb,HostFrame& f,FogHistoryKind kind,const nlvk::FrameState& state,
                                  const nlvk::AoSettings& s,const HostTarget& volume,bool atlasDrawn){
    auto& history=dev->host.fogHistory[unsigned(kind)];
    if(atlasDrawn){history.valid=false;return nullptr;}
    const uint64_t frame=dev->skyTextures.worldPasses.load(std::memory_order_relaxed);
    const unsigned budget=gpuBudgetLevel.load(std::memory_order_relaxed);
    if(!fogHistorySlots(dev,cb,f,history,volume.w,volume.h)){history.valid=false;return nullptr;}
    const auto distance=fogDistanceHistory(dev,cb,f,state,s,volume.w,volume.h,frame);
    if(!distance.current){history.valid=false;return nullptr;}
    const bool accepted=nlvk::fogHistoryAccepts(history.valid,history.frame,frame,true,!std::strcmp(history.map,state.map),
                                                history.budget==budget,false,distance.previous!=nullptr);
    if(history.valid&&history.frame+1==frame&&!distance.previous){
        static std::atomic<bool> logged{false};
        if(!logged.exchange(true))logf("FOGTEMPORAL no depth history");
    }

    float rows[65][4]{};
    fogCameraRows(f,state,s,rows);
    std::memcpy(rows[53],history.view,sizeof history.view);   // PreviousView c53..c56
    rows[64][1]=nlvk::fogHistoryWeight(accepted);
    const HostTarget& write=history.slot[history.next];
    const HostTarget& old=history.slot[1-history.next];
    using namespace nlvk::worldlighting;
    const auto shader=kind==FogHistoryKind::Regional?nlvk::fogTemporalKeepAlpha():nlvk::fogTemporal();
    HostPass pass;
    pass.name="fog temporal";pass.code=shader.code;pass.bytes=shader.bytes;
    pass.target=&write;pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[fogTemporal::Depth]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[fogTemporal::FogBuffer]={volume.view};
    pass.textures[fogTemporal::FogHistory]={old.view,true};                                       // bilinear reprojection, clamp
    pass.textures[fogTemporal::DepthHistory]={(distance.previous?distance.previous:distance.current)->view};   // point
    if(!hostDraw(dev,cb,f,pass,nlvk::Family::Fog)){history.valid=false;return nullptr;}

    history.next=1-history.next;history.valid=true;history.frame=frame;history.budget=budget;
    std::memcpy(history.view,state.view,sizeof history.view);
    std::snprintf(history.map,sizeof history.map,"%s",state.map);
    static std::atomic<int> lastKey{-1};
    const int key=int(kind)|int(accepted)<<1;
    const int before=lastKey.exchange(key);
    if(before<0||(before!=key&&NorthlightDiagnostics::enabled()))logf("FOGTEMPORAL %s kind=%s",accepted?"accepted":"reset",kind==FogHistoryKind::Regional?"regional":"imported");
    return &write;
}
