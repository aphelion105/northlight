#include "tideglass_caustic_bounce.h"

// Sunlight the waves throw back up onto undersides and walls. Only where the shadow maps can tell that the water is lit.
bool drawTideglassCausticBounce(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                const nlvk::SkyFrame& sky,const TideglassGroundMap& ground,const HostTarget& liquids,const HostTarget& effect,
                                const StaticSunFrame& sun,float storm,const TideglassCloudLight& clouds){
    using NorthlightLiquidArchive::LiquidMedia;
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const VkViewport viewport{0,0,float(w),float(h),0,settings.depthMax};
    const bool moon=tideglassSkyLight(state,sky).moon;
    const auto& source=sun.sources[moon?1:0];
    if(!source.mapsReady||!source.nearMap||source.sunFade<=0||!tideglassSurfaceReady(frame,cb,state,settings,viewport))return false;
    const auto media=tideglassLiquidMedia(dev,state);
    if(!media||media->texels.empty())return false;
    // The shader ends 110 yards out and looks for water up to 20 yards further.
    constexpr int reach=int(130/LiquidMedia::Unit)+1;
    const int x=int(std::floor((LiquidMedia::Zero-state.position[1])/LiquidMedia::Unit))-media->startX;
    const int y=int(std::floor((LiquidMedia::Zero-state.position[0])/LiquidMedia::Unit))-media->startY;
    bool nearby=false;
    for(int j=std::max(0,y-reach);j<=std::min(LiquidMedia::Side-1,y+reach)&&!nearby;++j)
        for(int i=std::max(0,x-reach);i<=std::min(LiquidMedia::Side-1,x+reach)&&!nearby;++i){
            const auto& cell=media->texels[size_t(j)*LiquidMedia::Width+i];
            nearby=cell[0]<=cell[1];
        }
    if(!nearby)return false;
    const HostTarget* neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    if(!neutral||!clearTideglassNeutral(dev,cb,frame,*neutral))return false;
    const auto ranges=tideglassLiquidRanges(dev,cb,frame,media);
    if(!ranges.view)return false;

    const auto& config=settings.water->config;
    const auto [style,overcast]=tideglassWeatheredWater(state,config,storm);
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,style,viewport,w,h,0,storm,ground,false);
    c[31][3]=overcast;
    HostPass pass;
    pass.name="Tideglass caustic bounce";pass.code=tideglass_caustic_bounce_spv;pass.bytes=sizeof tideglass_caustic_bounce_spv;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    tideglassCausticShadowRows(c,pass,sun,moon,*neutral,clouds);
    // A fading sun dims the bounce instead of its shadows, which would light water indoors.
    c[67][0]=1;
    c[71][0]=float(media->startX);c[71][1]=float(media->startY);c[71][2]=float(LiquidMedia::Side);c[71][3]=float(LiquidMedia::Zero);
    c[72][0]=float(1/LiquidMedia::Unit);c[72][1]=std::clamp(source.sunFade,0.f,1.f);
    pass.rows=c;pass.rowCount=std::size(c);
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]=ranges;pass.textures[8]={effect.view};pass.textures[9]={liquids.view};
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_DST_COLOR,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
                VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS caustic bounce active map=%s",state.map);
    record(cb,"NORTHLIGHT_TIDEGLASS_CAUSTIC_BOUNCE_PASS");
    return true;
}
