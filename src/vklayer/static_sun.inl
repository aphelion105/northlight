#include "StaticSunComposite_frag.h"
#include "static_sun_map_frag.h"
#include "static_sun_map_vert.h"
#include "static_sun_far.inl"

constexpr uint32_t SunMapSize=1024;
using SunRasterRows=float[4][4];
const HostTarget* drawActorSun(Device*,VkCommandBuffer,HostFrame&,const OpenPass&,const nlvk::FrameState&,const SunRasterRows&);

struct StaticSunFrame {
    const HostTarget *nearMap=nullptr,*farMap=nullptr;
    float nearRows[3][4]{},farRows[3][4]{};
    float nearOffset[3]{},farOffset[3]{};
    float fade[4]{};
    float strength=0;
    // Set by drawStaticSun (render maps) for drawStaticSunApply, which runs after the pre-AO copy.
    const HostTarget *normals=nullptr,*actorMap=nullptr;
    float sunFade=0;
    bool mapsReady=false;
};

void staticSunRasterRows(const NorthlightGI::Vec3& eye,const NorthlightGI::Vec3& sun,float radius,float depthSpan,
                         SunRasterRows& rows){
    using namespace NorthlightGI;
    const Vec3 right=normalized(cross(sun.z>.99f?Vec3(0,1,0):Vec3(0,0,1),sun));
    const Vec3 up=cross(sun,right);
    // Snap the frustum as the camera moves. Cache publications can replace
    // the caster list without changing the map's sample grid.
    const float texel=2.f*radius/float(SunMapSize);
    const Vec3 anchor=right*(std::round(dot(eye,right)/texel)*texel)+
                      up*(std::round(dot(eye,up)/texel)*texel)+sun*dot(eye,sun);
    const SunRasterRows values={
        {right.x/radius,right.y/radius,right.z/radius,0.f},
        {up.x/radius,up.y/radius,up.z/radius,0.f},
        {sun.x/depthSpan,sun.y/depthSpan,sun.z/depthSpan,.5f},
        {anchor.x,anchor.y,anchor.z,0.f}
    };
    std::memcpy(rows,values,sizeof rows);
}

bool rasterStaticSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const DeviceArena& casters,
                     const HostTarget& target,const SunRasterRows& rows,const char* name){
    HostPass pass;
    pass.name=name;pass.code=static_sun_map_frag_spv;pass.bytes=sizeof static_sun_map_frag_spv;
    pass.vertexCode=static_sun_map_vert_spv;pass.vertexBytes=sizeof static_sun_map_vert_spv;
    pass.vertexCount=casters.faceCount*3;pass.target=&target;pass.clearTarget=true;
    pass.extraLayout=dev->host.staticMirror.pipelineLayout;pass.extraSet=casters.set;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,VK_COLOR_COMPONENT_R_BIT};
    return hostDraw(dev,cb,frame,pass);
}

bool drawStaticSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,StaticSunFrame& output){
    auto nearCasters=staticMirrorScene(dev,state);
    auto farCasters=settings.staticShadowFar?staticSunFarCasters(dev,state):nullptr;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Let the offscreen fixture publish its tiny generated caches in a single recording.
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");pose&&!std::strncmp(pose,"static-sun",10)){
        {
            std::lock_guard<std::mutex> guard(hostLock);
            if(dev->host.staticMirror.pending.valid())dev->host.staticMirror.pending.wait();
            if(dev->host.staticSunFar.pending.valid())dev->host.staticSunFar.pending.wait();
        }
        if(!nearCasters)nearCasters=staticMirrorScene(dev,state);
        if(!farCasters&&settings.staticShadowFar)farCasters=staticSunFarCasters(dev,state);
    }
#endif
    if(!nearCasters||!nearCasters->faceCount)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *nearMap,*farMap=nullptr,*normals;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        nearMap=hostTarget(dev,frame,"static sun map",SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
        if(farCasters)farMap=hostTarget(dev,frame,"static sun far map",SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
        if(!nearMap||!normals)return false;
        try {
            auto& pins=frame.staticMirrorPins;
            for(const auto& casters:{nearCasters,farCasters})
                if(casters&&std::find(pins.begin(),pins.end(),casters)==pins.end())pins.push_back(casters);
        }catch(const std::bad_alloc&){return false;}
    }

    using namespace NorthlightGI;
    const Vec3 sun(state.lightDirection[0],state.lightDirection[1],state.lightDirection[2]);
    const Vec3 eye(state.position[0],state.position[1],state.position[2]);
    SunRasterRows nearRows{},farRows{};
    staticSunRasterRows(eye,sun,120.f,640.f,nearRows);
    if(!rasterStaticSun(dev,cb,frame,*nearCasters,*nearMap,nearRows,"static sun map"))return false;
    if(farMap){
        staticSunRasterRows(eye,sun,NorthlightShadowCascades::StaticRadius,FarDepthSpan,farRows);
        if(!rasterStaticSun(dev,cb,frame,*farCasters,*farMap,farRows,"static sun far map"))farMap=nullptr;
    }

    output.nearMap=nearMap;output.farMap=farMap;
    std::memcpy(output.nearRows,nearRows,sizeof output.nearRows);
    for(unsigned i=0;i<3;++i)output.nearOffset[i]=state.position[i]-nearRows[3][i];
    output.fade[0]=74.f;output.fade[1]=106.f;
    if(farMap){
        std::memcpy(output.farRows,farRows,sizeof output.farRows);
        for(unsigned i=0;i<3;++i)output.farOffset[i]=state.position[i]-farRows[3][i];
        output.fade[2]=NorthlightShadowCascades::FarRadius*(5.f/6.f);
        output.fade[3]=NorthlightShadowCascades::FarRadius;
    }
    // At low sun angles distant off-cache geometry can cast into this crop.
    const float sunFade=std::clamp((sun.z-.15f)*10.f,0.f,1.f);
    output.strength=settings.staticShadows*.01f*sunFade;
    output.sunFade=sunFade;
    output.normals=normals;
    output.actorMap=settings.actorShadows?drawActorSun(dev,cb,frame,world,state,nearRows):nullptr;
    output.mapsReady=true;
    return true;
}

// Apply half of the static sun: D3D9 shades shadows after its pre-AO copy, so the caller runs this after that copy.
bool drawStaticSunApply(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const HostTarget& water,const HostTarget& effect,
                        const StaticSunFrame& output){
    if(!output.mapsReady)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *nearMap=output.nearMap,*farMap=output.farMap,*normals=output.normals;
    const HostTarget* actorMap=output.actorMap;
    const float sunFade=output.sunFade;
    const auto* scene=hostSceneCopy(dev,cb,frame);
    if(!scene)return false;
    const auto& projection=state.projection;
    float rows[110][4]{};
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(output.nearOffset,3,rows[6]);
    std::memcpy(rows[7],output.nearRows,sizeof output.nearRows);
    rows[14][0]=rows[14][2]=1.f;
    if(actorMap){
        std::memcpy(rows[10],output.nearRows,sizeof output.nearRows);
        for(float& component:rows[12])component=-component;
        rows[12][3]+=1.f;
        std::copy_n(output.nearOffset,3,rows[13]);rows[14][1]=1.f;
    }
    std::copy_n(state.lightDirection,3,rows[16]);
    std::copy_n(state.direct,3,rows[17]);std::copy_n(state.ambient,3,rows[18]);
    rows[21][0]=settings.staticShadows*.01f;rows[21][1]=settings.staticShadowSoftness*.01f;
    rows[21][2]=settings.staticShadowContactRadius*.01f;
    const auto& fog=state.fog;
    if(fog.on&&fog.x<0.f){
        rows[23][0]=(1.f-fog.y)/fog.x;rows[23][1]=-fog.y/fog.x;
        rows[24][0]=fog.r;rows[24][1]=fog.g;rows[24][2]=fog.b;rows[24][3]=fog.power;
    }
    std::copy_n(output.fade,4,rows[38]);
    if(farMap){
        std::memcpy(rows[34],output.farRows,sizeof output.farRows);
        std::copy_n(output.farOffset,3,rows[37]);
        rows[39][0]=1.f;
    }
    rows[76][0]=sunFade;rows[76][1]=1.f;

    HostPass resolve;
    resolve.name="world normals";resolve.code=world_normals_frag_spv;resolve.bytes=sizeof world_normals_frag_spv;
    resolve.target=normals;resolve.rows=rows;resolve.rowCount=std::size(rows);
    resolve.textures[0]={scene->view};
    resolve.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,resolve))return false;
    resolve.name="static sun resolve";resolve.code=StaticSunComposite_frag_spv;resolve.bytes=sizeof StaticSunComposite_frag_spv;
    resolve.target=nullptr;resolve.textures[2]={water.view};resolve.textures[3]={effect.view};
    // The shared resolver statically declares every cascade. Disabled cascades
    // still require valid descriptors even though their coverage flags are off.
    for(unsigned binding=5;binding<=12;++binding)resolve.textures[binding]={nearMap->view};
    if(actorMap)resolve.textures[6]={actorMap->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(farMap)resolve.textures[7]={farMap->view};
    resolve.textures[14]={normals->view};resolve.textures[15]={nearMap->view};
    resolve.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,resolve))return false;
    if(farMap){
        if(!dev->host.staticSunFar.drawn.exchange(true))
            logf("STATICSUN far active map=%s strength=%u",state.map,settings.staticShadows);
        record(cb,"NORTHLIGHT_STATIC_SUN_FAR_PASS");
    }
    return true;
}
