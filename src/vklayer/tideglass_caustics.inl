// The caustics' shadow test: the frame's own cascades, read at the bed (tideglass_caustics.hlsl).
#include "tideglass_caustics.h"
#include "tideglass_caustic_visibility.h"

// The share of the sun or moon that the procedural clouds let through: a texel for the volumetric ones, a number for the flat ones.
struct TideglassCloudLight {
    HostTexture volume;
    float share=1;
    bool dims()const{return volume.view||share<1;}
};

// Rows 58 to 70 and 73, textures 3 to 7 and 10. Without maps the light stays unshadowed.
void tideglassCausticShadowRows(float (&c)[96][4],HostPass& pass,const StaticSunFrame& sun,bool moon,const HostTarget& neutral,
                                const TideglassCloudLight& clouds){
    c[73][0]=clouds.share;c[73][1]=clouds.volume.view?1.f:0.f;
    pass.textures[10]=clouds.volume.view?clouds.volume:HostTexture{neutral.view};
    for(unsigned i=58;i<=70;++i)std::fill_n(c[i],4,0.f);
    for(unsigned i=3;i<=7;++i)pass.textures[i]={neutral.view};
    const auto& source=sun.sources[moon?1:0];
    if(!source.mapsReady||!source.nearMap)return;
    std::memcpy(c[58],source.nearRows,sizeof source.nearRows);std::copy_n(source.nearOffset,3,c[61]);
    pass.textures[3]={source.nearMap->view};
    std::copy_n(source.fade,2,c[66]);
    if(source.farMap){
        std::memcpy(c[62],source.farRows,sizeof source.farRows);std::copy_n(source.farOffset,3,c[65]);
        std::copy_n(source.fade+2,2,c[66]+2);
        pass.textures[4]={source.farMap->view};
    }
    c[67][0]=std::clamp(source.sunFade,0.f,1.f);
    const HostTarget* actors[]={source.nearActors,source.farActors,source.detailMap};
    for(unsigned i=0;i<3;++i)if(actors[i]){
        c[67][i+1]=1;
        pass.textures[5+i]={actors[i]->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    }
    if(!source.detailMap)return;
    // The D3D9 form flips the rows and shifts half a texel, see drawSunActors.
    constexpr float texel=1.f/NorthlightActorShadowMap::Size;
    const float* m=source.actorMatrix;
    for(unsigned k=0;k<4;++k){c[68][k]=m[4*k];c[69][k]=-m[4*k+1];c[70][k]=m[4*k+2];}
    c[68][3]+=texel;c[69][3]+=texel;
}

// Adds the light the surface pass set aside. After AO and the lighting composite, which redraw the scene from older copies.
bool drawTideglassCaustics(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::SkyFrame& sky,
                           const VkViewport& liquidViewport,const HostTarget& light,const HostTarget& effect,const StaticSunFrame& sun,
                           const TideglassCloudLight& clouds){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const HostTarget* neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    if(!neutral||!clearTideglassNeutral(dev,cb,frame,*neutral))return false;
    float c[96][4]{};
    tideglassViewRows(c,state,liquidViewport,w,h);
    HostPass pass;
    pass.name="Tideglass caustics";pass.code=tideglass_caustics_spv;pass.bytes=sizeof tideglass_caustics_spv;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    tideglassCausticShadowRows(c,pass,sun,tideglassSkyLight(state,sky).moon,*neutral,clouds);
    pass.rows=c;pass.rowCount=std::size(c);
    pass.textures[2]={light.view};pass.textures[8]={effect.view};
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
                VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    static std::atomic<bool> logged[2]{};
    const bool shadowed=c[67][0]>0;
    if(!logged[shadowed].exchange(true))logf("TIDEGLASS caustics active map=%s shadowed=%d",state.map,int(shadowed));
    record(cb,"NORTHLIGHT_TIDEGLASS_CAUSTICS_PASS");
    return true;
}

// Where the sun or moon reaches the scene below the surface. Null leaves the caustics there unshadowed.
const HostTarget* tideglassCausticVisibility(Device* dev,VkCommandBuffer cb,HostFrame& frame,const float (&water)[96][4],const HostTexture& depth,
                                             const StaticSunFrame& sun,bool moon,const HostTarget& neutral,
                                             const TideglassCloudLight& clouds){
    if(!sun.sources[moon?1:0].mapsReady&&!clouds.dims())return nullptr;
    float c[96][4];
    std::memcpy(c,water,sizeof c);
    HostPass pass;
    pass.name="Tideglass caustic visibility";pass.code=tideglass_caustic_visibility_spv;pass.bytes=sizeof tideglass_caustic_visibility_spv;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        pass.target=hostTarget(dev,frame,"Tideglass caustic visibility",frame.world.key.w,frame.world.key.h,VK_FORMAT_R8_UNORM);
    }
    if(!pass.target)return nullptr;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral.view});
    tideglassCausticShadowRows(c,pass,sun,moon,neutral,clouds);
    pass.textures[1]=depth;
    pass.rows=c;pass.rowCount=std::size(c);
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass)?pass.target:nullptr;
}
