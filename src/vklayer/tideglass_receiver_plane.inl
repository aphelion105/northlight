#include "tideglass_liquid_archive.inl"
#include "tideglass_receiver_plane.h"

struct TideglassReceiverPlane {float height,x,y;};
struct TideglassReceiverOwnership {const HostTarget* mask;TideglassReceiverPlane plane;};

std::optional<TideglassReceiverPlane> tideglassReceiverPlane(Device* dev,const nlvk::FrameState& state){
    if(!state.camera||!state.map[0])return {};
    std::lock_guard<std::mutex> guard(hostLock);
    auto* archive=tideglassLiquidArchive(dev);
    if(!archive)return {};
    float submerged=0;
    archive->sample(state.map,state.position,submerged);
    if(submerged>0||!archive->window.cells)return {};

    // Try the water below the eye first, then sample ahead of a shoreline camera.
    // Four neighbouring samples keep a sloping or mixed liquid from proposing a plane.
    constexpr float distances[]{0,8,24,48,96};
    constexpr float neighbours[][2]{{-.75f,0},{.75f,0},{0,-.75f},{0,.75f}};
    const float z=state.position[2];
    for(float distance:distances){
        const float x=state.position[0]+distance*state.inverseView[8],y=state.position[1]+distance*state.inverseView[9];
        const auto water=archive->window.sample(x,y,z);
        if(water.kind!=WaterHostLiquidWater||!(z-water.surface>.05f&&z-water.surface<128.f))continue;
        if(std::all_of(std::begin(neighbours),std::end(neighbours),[&](const auto& offset){
            const auto sample=archive->window.sample(x+offset[0],y+offset[1],z);
            return sample.kind==water.kind&&sample.wmo==water.wmo&&sample.style==water.style&&
                   std::abs(water.surface-sample.surface)<=.02f;
        }))return TideglassReceiverPlane{water.surface,x,y};
    }
    return {};
}

std::optional<TideglassReceiverOwnership> drawTideglassReceiverOwnership(Device* dev,VkCommandBuffer cb,HostFrame& frame,
        const nlvk::FrameState& state,const HostPass& surfaceInputs,const float (&waterRows)[96][4]){
    const auto plane=tideglassReceiverPlane(dev,state);
    if(!plane)return {};
    const HostTarget* mask;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        mask=hostTarget(dev,frame,"Tideglass receiver ownership",frame.world.key.w,frame.world.key.h,VK_FORMAT_R8_UNORM);
    }
    if(!mask)return {};
    float rows[50][4]{};
    std::memcpy(rows,waterRows,9*sizeof rows[0]);
    rows[49][0]=plane->height;rows[49][1]=plane->x;rows[49][2]=plane->y;rows[49][3]=128.f;
    HostPass pass;
    pass.name="Tideglass receiver ownership";pass.target=mask;
    pass.code=tideglass_receiver_plane_spv;pass.bytes=sizeof tideglass_receiver_plane_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]=surfaceInputs.textures[0];pass.textures[1]=surfaceInputs.textures[1];
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return {};
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS receiver plane ready map=%s height=%.3f xy=%.3f,%.3f viewport=%.3f,%.3f %.0fx%.0f",
                                   state.map,plane->height,plane->x,plane->y,rows[0][0],rows[0][1],rows[0][2],rows[0][3]);
    record(cb,fmt("NORTHLIGHT_TIDEGLASS_RECEIVER_PLANE height=%.3f xy=%.3f,%.3f",plane->height,plane->x,plane->y));
    return TideglassReceiverOwnership{mask,*plane};
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_receiver_plane_view_frag.h"
void inspectTideglassReceiverOwnership(Device* dev,VkCommandBuffer cb,HostFrame& frame,const TideglassReceiverOwnership& ownership){
    HostPass view;
    view.name="Tideglass receiver plane inspection";
    view.code=tideglass_receiver_plane_view_frag_spv;view.bytes=sizeof tideglass_receiver_plane_view_frag_spv;
    view.textures[0]={ownership.mask->view};
    view.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,view,nlvk::Family::Tideglass))logf("TIDEGLASS receiver plane fixture height=%.3f",ownership.plane.height);
}
#endif
