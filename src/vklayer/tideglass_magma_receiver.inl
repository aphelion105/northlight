#include "tideglass_magma_receiver_frag.h"
#include "tideglass_magma_halo.h"
#include "tideglass_magma_shade.h"
#include "tideglass_magma_glow.h"
#include "tideglass_magma_patterns.inl"
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_magma_receiver_view_frag.h"
#endif

bool magmaGlowHalo(Device* dev,HostFrame& frame,uint32_t width,uint32_t height){
    auto& host=dev->host;
    if(!host.magmaGlowSupported)return false;
    if(!host.magmaGlowSampler){
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.minFilter=info.magFilter=VK_FILTER_LINEAR;info.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU=info.addressModeV=info.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.maxLod=VK_LOD_CLAMP_NONE;
        if(dev->CreateSampler(dev->handle,&info,nullptr,&host.magmaGlowSampler)!=VK_SUCCESS)return false;
    }
    if(frame.magmaGlowMips)return true;
    uint32_t levels=1;
    for(uint32_t span=std::max(width,height);span>1;span/=2)++levels;
    constexpr VkImageUsageFlags use=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if(hostImage(dev,width,height,VK_FORMAT_R16G16B16A16_SFLOAT,frame.magmaGlowHalo,use,1,VK_IMAGE_ASPECT_COLOR_BIT,levels))
        frame.magmaGlowMips=magmaMipView(dev,frame.magmaGlowHalo,levels);
    if(!frame.magmaGlowMips){hostFreeImage(dev,frame.magmaGlowHalo);return false;}
    frame.magmaGlowLevels=levels;
    return true;
}

const HostTarget* drawTideglassMagmaHalo(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                       const VkViewport& viewport,const HostTarget& receiver,const HostTarget& prefix,bool glow){
    const auto& p=state.projection;
    if(!state.camera||!state.projectionLive||!(p.px>0&&p.py>0&&p.nearZ>0&&p.farZ>p.nearZ))return nullptr;
    constexpr unsigned scale=4;
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const unsigned width=std::max(1u,w/scale),height=std::max(1u,h/scale);
    const HostTarget* target;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        target=glow&&magmaGlowHalo(dev,frame,width,height)?&frame.magmaGlowHalo:
            hostTarget(dev,frame,"Tideglass magma halo",width,height,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!target)return nullptr;
    float rows[10][4]{};
    tideglassViewRows(rows,state,viewport,w,h);
    rows[9][0]=1.f/width;rows[9][1]=float(scale);
    HostPass pass;
    pass.name="Tideglass magma halo";pass.target=target;
    pass.code=tideglass_magma_halo_spv;pass.bytes=sizeof tideglass_magma_halo_spv;
    pass.textures[0]={receiver.view};pass.textures[1]={prefix.view};
    pass.rows=rows;pass.rowCount=std::size(rows);
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    if(target==&frame.magmaGlowHalo)generateMagmaMips(dev,cb,*target,frame.magmaGlowLevels);
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma halo prepared %ux%u source=typed-receiver",width,height);
    record(cb,"NORTHLIGHT_TIDEGLASS_MAGMA_HALO");
    return target;
}

const HostTarget* tideglassMagmaNeutral(Device* dev,VkCommandBuffer cb,HostFrame& frame){
    const HostTarget* neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    if(!neutral)return nullptr;
    HostPass clear;
    clear.name="Tideglass neutral";clear.target=neutral;
    clear.code=tideglass_surface_neutral_frag_spv;clear.bytes=sizeof tideglass_surface_neutral_frag_spv;
    return hostDraw(dev,cb,frame,clear,nlvk::Family::Tideglass)?neutral:nullptr;
}

void tideglassMagmaFogRows(const nlvk::FrameState& state,float (*rows)[4]){
    const auto& p=state.projection;
    rows[14][0]=state.fog.r;rows[14][1]=state.fog.g;rows[14][2]=state.fog.b;
    const auto [fogStart,fogEnd]=NorthlightWater::fogRange(state.fog.on?state.fog.x:0.f,state.fog.y,p.farZ);
    rows[15][0]=fogStart;rows[15][1]=fogEnd;
}

void drawTideglassMagmaShade(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const Config& config,
                            const VkViewport& viewport,const HostTarget& receiver,const HostTarget& halo){
    if(!config.enable||!config.lava||!state.hazeInputs)return;
    const auto* patterns=magmaPatterns(dev,cb,frame);
    if(!patterns)return;
    const auto* neutral=tideglassMagmaNeutral(dev,cb,frame);
    if(!neutral)return;

    float rows[96][4]{};
    tideglassViewRows(rows,state,viewport,frame.world.key.w,frame.world.key.h);
    rows[9][0]=config.testSeconds>=0.f?config.testSeconds:float(std::fmod(GetTickCount64()*.001,86400.));
    tideglassMagmaFogRows(state,rows);
    // The Native shader uses the screen-measured halo at shores when terrain is absent.
    // No motion map has been captured for this pass, so agitation stays zero.
    HostPass pass;
    pass.name="Tideglass magma shade";
    pass.code=tideglass_magma_shade_spv;pass.bytes=sizeof tideglass_magma_shade_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={receiver.view};
    for(unsigned slot:{5u,6u,7u,8u})pass.textures[slot]={neutral->view,true};
    constexpr auto sampled=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    using M=MagmaPatterns;
    pass.textures[9]={patterns->images[M::Cells].sampled(),true,sampled,patterns->linear};
    pass.textures[10]={patterns->images[M::Noise].sampled(),true,sampled,patterns->linear};
    pass.textures[11]={patterns->images[M::Foam].sampled(),true,sampled,patterns->linear};
    pass.textures[12]={patterns->images[M::Random].sampled(),false,sampled,patterns->point};
    pass.textures[13]={patterns->images[M::Flow].sampled(),true,sampled,patterns->linear};
    pass.textures[14]={halo.view,true};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return;
    if(patterns->ready){
        std::lock_guard<std::mutex> guard(hostLock);
        frame.usesMagmaPatterns=true;
    }
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma shade active source=Native patterns=authored shore=screen agitation=unavailable");
    record(cb,"NORTHLIGHT_TIDEGLASS_MAGMA_SHADE");
}

void drawTideglassMagmaGlow(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const Config& config,
                           const VkViewport& viewport,const HostTarget& receiver,const HostTarget& halo,
                           const HostTarget& water,const HostTarget& effect){
    if(!config.enable||!config.lava||!state.hazeInputs||&halo!=&frame.magmaGlowHalo||!frame.magmaGlowMips)return;
    const auto* neutral=tideglassMagmaNeutral(dev,cb,frame);
    const auto* scene=neutral?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    if(!scene)return;

    float rows[92][4]{};
    tideglassViewRows(rows,state,viewport,frame.world.key.w,frame.world.key.h);
    tideglassMagmaFogRows(state,rows);
    rows[9][0]=1.f/halo.w;rows[9][1]=1.f/halo.h;rows[9][2]=4.f;
    rows[9][3]=.5f*viewport.height*state.projection.py;
    HostPass pass;
    pass.name="Tideglass magma glow";pass.code=tideglass_magma_glow_spv;pass.bytes=sizeof tideglass_magma_glow_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={receiver.view};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view};
    pass.textures[3]={frame.magmaGlowMips,true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,dev->host.magmaGlowSampler};
    for(unsigned slot:{4u,5u,7u,8u})pass.textures[slot]={neutral->view,true};
    pass.textures[6]={water.view};pass.textures[15]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma glow active source=Native shore=screen haloLevels=%u",frame.magmaGlowLevels);
    record(cb,"NORTHLIGHT_TIDEGLASS_MAGMA_GLOW");
}

const HostTarget* drawTideglassMagmaReceiver(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                           const nlvk::AoSettings& settings,const VkViewport& viewport,[[maybe_unused]] const HostTarget& replayed,
                                           const HostTarget& magma,const HostTarget& water,const HostTarget& effect,unsigned draws,bool bracket,[[maybe_unused]] bool colourBracket){
    if(frame.world.key.owner!=cb)return nullptr;
    const HostTarget *prefix=nullptr,*magmaBefore=nullptr,*magmaAfter=nullptr,*target;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        for(const auto& [name,image]:frame.targets){
            if(std::strcmp(name,WaterSceneDepth)==0)prefix=&image;
            else if(std::strcmp(name,MagmaDepthBefore)==0)magmaBefore=&image;
            else if(std::strcmp(name,MagmaDepthAfter)==0)magmaAfter=&image;
        }
        if(!prefix||(bracket&&(!magmaBefore||!magmaAfter)))return nullptr;
        target=hostTarget(dev,frame,"Tideglass magma receiver",frame.world.key.w,frame.world.key.h,VK_FORMAT_R32G32_SFLOAT);
    }
    if(!target)return nullptr;
    HostPass pass;
    pass.name="Tideglass magma receiver";pass.target=target;
    pass.code=tideglass_magma_receiver_frag_spv;pass.bytes=sizeof tideglass_magma_receiver_frag_spv;
    const float rows[][4]={{float(bracket),0,0,0}};
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={magma.view};pass.textures[1]={water.view};
    pass.textures[2]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[3]={bracket?magmaBefore->view:prefix->view};pass.textures[4]={effect.view};
    pass.textures[5]={bracket?magmaAfter->view:prefix->view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma receiver active material=magma draws=%u prefix=verified",draws);
    if(bracket){
        static std::atomic<bool> bracketLogged{false};
        if(!bracketLogged.exchange(true))logf("TIDEGLASS magma receiver validates causal depth and projected coverage");
    }
    record(cb,fmt("NORTHLIGHT_TIDEGLASS_MAGMA_RECEIVER draws=%u",draws));
    const auto* halo=drawTideglassMagmaHalo(dev,cb,frame,state,viewport,*target,*prefix,settings.tideglassMagmaGlow);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* mode=std::getenv("NORTHLIGHT_VKLAYER_MAGMA_RECEIVER_VIEW");
    const int viewMode=mode?std::atoi(mode):0;
    const bool projectedOnly=viewMode==4;
    const bool nativeColour=viewMode==5;
    const auto* before=viewMode==3?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass,"Tideglass magma before"):nullptr;
#else
    constexpr bool projectedOnly=false,nativeColour=false;
#endif
    if(halo&&settings.water&&settings.tideglassMagmaShade&&!projectedOnly&&!nativeColour)drawTideglassMagmaShade(dev,cb,frame,state,settings.water->config,viewport,*target,*halo);
    if(halo&&settings.water&&settings.tideglassMagmaGlow&&!projectedOnly&&!nativeColour)drawTideglassMagmaGlow(dev,cb,frame,state,settings.water->config,viewport,*target,*halo,water,effect);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(viewMode){
        const HostTarget *colourBefore=nullptr,*colourAfter=nullptr,*colourFinal=nullptr;
        if(nativeColour&&colourBracket){
            colourFinal=hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass);
            std::lock_guard<std::mutex> guard(hostLock);
            for(const auto& [name,image]:frame.targets){
                if(std::strcmp(name,MagmaColourBefore)==0)colourBefore=&image;
                if(std::strcmp(name,MagmaColourAfter)==0)colourAfter=&image;
            }
        }
        if(nativeColour&&(!colourBefore||!colourAfter||!colourFinal))return target;
        const auto* after=before?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
        const bool inspectHalo=viewMode==2&&halo;
        const float viewRows[][4]={{nativeColour?5.f:projectedOnly?4.f:after?3.f:inspectHalo?2.f:1.f,float(bracket),0,0}};
        HostPass view;
        view.name="Tideglass magma receiver view";
        view.code=tideglass_magma_receiver_view_frag_spv;view.bytes=sizeof tideglass_magma_receiver_view_frag_spv;
        view.textures[0]={target->view};
        view.textures[1]={inspectHalo?halo->view:target->view};
        view.textures[2]={after?before->view:target->view};
        view.textures[3]={after?after->view:target->view};
        view.textures[4]={replayed.view};view.textures[5]={water.view};view.textures[6]={effect.view};
        view.textures[7]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        view.textures[8]=pass.textures[3];view.textures[9]=pass.textures[5];
        view.textures[10]={colourBefore?colourBefore->view:target->view};
        view.textures[11]={colourAfter?colourAfter->view:target->view};
        view.textures[12]={colourFinal?colourFinal->view:target->view};
        view.rows=viewRows;view.rowCount=std::size(viewRows);
        view.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
        if(hostDraw(dev,cb,frame,view,nlvk::Family::Tideglass)&&(after||projectedOnly||nativeColour)){
            static std::atomic<bool> witnessed{false};
            if(!witnessed.exchange(true))logf("TIDEGLASS magma witness active source=%s classification=full-frame",
                                           nativeColour?"native-block-colour":projectedOnly?"projected-coverage":"before-after-world");
        }
    }
#endif
    return target;
}
