#include "AtmosphereVolumeReflectedClouds_frag.h"
#include "tideglass_cloud_rays.h"
#include "tideglass_reflected_clouds.h"

// Lays the fog clouds along each mirrored ray over the reflection drawTideglassReflections resolved. The fog passes run after
// the water and only reach the surface itself. `water` holds the rows and textures of that reflection.
bool drawTideglassReflectedClouds(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                  const FogCloudInputs& clouds,const HostPass& water,const float (&waterRows)[96][4]){
    const uint32_t w=frame.world.key.w,h=frame.world.key.h;
    // The clouds are soft, so half the resolution is enough, as in the direct view.
    const uint32_t width=std::min(uint32_t(waterRows[46][0]),std::max(1u,w/2)),height=std::min(uint32_t(waterRows[46][1]),std::max(1u,h/2));
    float cloudRows[112][4]{},coverage=0.f;
    HostPass march;
    if(!prepareFogClouds(dev,cb,frame,state,settings,clouds,cloudRows,march,coverage))return false;
    const HostTarget *scenery,*colors,*rays,*fog;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        scenery=hostTarget(dev,frame,"Tideglass reflection rays",w,h,VK_FORMAT_R32G32B32A32_SFLOAT);
        colors=hostTarget(dev,frame,"Tideglass reflection colors",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        rays=hostTarget(dev,frame,"Tideglass cloud rays",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        fog=hostTarget(dev,frame,"Tideglass reflected clouds",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!scenery||!colors||!rays||!fog)return false;

    float rows[96][4];
    std::memcpy(rows,waterRows,sizeof rows);
    rows[49][0]=waterRows[46][0];rows[49][1]=waterRows[46][1];
    rows[46][0]=float(width);rows[46][1]=float(height);
    rows[79][0]=float(w)/width-1;rows[79][1]=float(h)/height-1;rows[79][2]=float(width);rows[79][3]=float(height);

    HostPass trace;
    std::copy(std::begin(water.textures),std::end(water.textures),trace.textures);
    trace.textures[12]={scenery->view};
    trace.name="Tideglass cloud rays";trace.code=tideglass_cloud_rays_spv;trace.bytes=sizeof tideglass_cloud_rays_spv;
    trace.target=rays;trace.viewport={{0,0},{width,height}};trace.rows=rows;trace.rowCount=std::size(rows);

    march.name="Tideglass reflected clouds";
    march.code=AtmosphereVolumeReflectedClouds_frag_spv;march.bytes=sizeof AtmosphereVolumeReflectedClouds_frag_spv;
    march.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    march.textures[12]={rays->view};
    fogShadowPlaceholders(frame,march);
    march.target=fog;march.viewport=trace.viewport;

    HostPass resolve=trace;
    resolve.textures[2].linear=false;resolve.textures[12]={fog->view};
    resolve.name="Tideglass reflected clouds resolve";
    resolve.code=tideglass_reflected_clouds_spv;resolve.bytes=sizeof tideglass_reflected_clouds_spv;
    resolve.target=colors;resolve.viewport={};resolve.loadTarget=true;
    resolve.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,
                   VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,0xf};
    if(!hostDraw(dev,cb,frame,trace,nlvk::Family::Tideglass)||!hostDraw(dev,cb,frame,march,nlvk::Family::Tideglass)||
       !hostDraw(dev,cb,frame,resolve,nlvk::Family::Tideglass))return false;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS reflected fog clouds active map=%s coverage=%.3f",state.map,coverage);
    record(cb,"NORTHLIGHT_TIDEGLASS_REFLECTED_CLOUDS_PASS");
    return true;
}
