#include "tideglass_magma_receiver_frag.h"
#include "tideglass_magma_halo.h"
#include "tideglass_magma_halo_fel.h"
#include "tideglass_magma_shade.h"
#include "tideglass_magma_glow.h"
#include "tideglass_magma_patterns.inl"
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_magma_receiver_view_frag.h"
#endif

// The palette follows the texture, so its 16x16 mip is hashed on upload. Unknown art keeps the ordinary colours.
void liquidImageCreated(Device* dev,VkImage image,const VkImageCreateInfo& info){
    if(!tideglassFamilyOn())return;
    liquidImageGone(dev,image);   // handles are reused
    LiquidImage entry;
    const auto side=info.extent.width;
    if(info.imageType!=VK_IMAGE_TYPE_2D||info.arrayLayers!=1||info.samples!=VK_SAMPLE_COUNT_1_BIT||!(info.usage&VK_IMAGE_USAGE_SAMPLED_BIT)||
       side!=info.extent.height||!nlvk::weathertex::formatCode(unsigned(info.format),entry.code,entry.bgra))return;
    while(entry.level<info.mipLevels&&(side>>entry.level)>16)++entry.level;
    if(entry.level>=info.mipLevels||(side>>entry.level)!=16)return;
    std::lock_guard<std::mutex> guard(objectLock);
    dev->liquidTextures.images[image]=entry;
}

void liquidImageGone(Device* dev,VkImage image){
    std::lock_guard<std::mutex> guard(objectLock);
    auto& textures=dev->liquidTextures;
    const auto found=textures.images.find(image);
    if(found==textures.images.end())return;
    if(found->second.fel)textures.fel.fetch_sub(1,std::memory_order_relaxed);
    textures.images.erase(found);
}

void liquidUpload(Device* dev,VkBuffer source,VkImage image,uint32_t count,const VkBufferImageCopy* regions){
    if(!tideglassFamilyOn())return;
    std::lock_guard<std::mutex> guard(objectLock);
    auto& textures=dev->liquidTextures;
    const auto found=textures.images.find(image);
    if(found==textures.images.end())return;
    auto& entry=found->second;
    for(uint32_t i=0;i<count;++i){
        const auto& r=regions[i];
        if(r.imageSubresource.mipLevel!=entry.level)continue;
        const bool whole=!r.imageOffset.x&&!r.imageOffset.y&&r.imageExtent.width==16&&r.imageExtent.height==16;
        const size_t need=nlvk::weathertex::levelBytes(entry.code,16,16,r.bufferRowLength);
        const unsigned char* bytes=whole?bufferBytes(dev,source,r.bufferOffset,need):nullptr;
        const auto id=NorthlightTextureIdentity::identify(bytes,need,entry.code,16,16,entry.bgra,nlvk::weathertex::rowPitch(entry.code,r.bufferRowLength));
        const auto hash=entry.code==NorthlightTextureIdentity::A8R8G8B8?id.rgba:id.hash;
        bool fel=id.format&&NorthlightLiquidTexture::identifyLiquidMip(hash)==NorthlightLiquidTexture::LiquidSurface::Fel;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const char* knob=std::getenv("NORTHLIGHT_TEST_FEL_TEXTURE"))fel=fel||(id.format&&hash==std::strtoull(knob,nullptr,16));
#endif
        if(fel==entry.fel)continue;
        entry.fel=fel;
        if(fel)textures.fel.fetch_add(1,std::memory_order_relaxed);
        else textures.fel.fetch_sub(1,std::memory_order_relaxed);
    }
}

bool felMagmaDraw(Device* dev,VkCommandBuffer cb,uint32_t firstInstance){
    if(!dev->liquidTextures.fel.load(std::memory_order_relaxed))return false;
    const auto& bind=blobshadow::bind(dev,cb);
    if(bind.cb!=cb)return false;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto& placed=dev->blobShadow.placed;
    const auto fel=[&](VkImage image){
        const auto found=dev->liquidTextures.images.find(image);
        return found!=dev->liquidTextures.images.end()&&found->second.fel;
    };
    unsigned index=0;
    return boundSetHit(placed,bind.sets,bind.pushed,fel,index)||recordHit(dev,placed,bind.sets,firstInstance,fel);
}

bool magmaGlowHalo(Device* dev,HostFrame& frame,uint32_t width,uint32_t height,bool colours){
    auto& host=dev->host;
    if(!host.magmaGlowSupported)return false;
    if(!host.magmaGlowSampler){
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.minFilter=info.magFilter=VK_FILTER_LINEAR;info.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU=info.addressModeV=info.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.maxLod=VK_LOD_CLAMP_NONE;
        if(dev->CreateSampler(dev->handle,&info,nullptr,&host.magmaGlowSampler)!=VK_SUCCESS)return false;
    }
    uint32_t levels=1;
    for(uint32_t span=std::max(width,height);span>1;span/=2)++levels;
    constexpr VkImageUsageFlags use=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const auto mipped=[&](HostTarget& image,VkImageView& mips){
        if(mips)return true;
        if(hostImage(dev,width,height,VK_FORMAT_R16G16B16A16_SFLOAT,image,use,1,VK_IMAGE_ASPECT_COLOR_BIT,levels))
            mips=magmaMipView(dev,image,levels);
        if(!mips)hostFreeImage(dev,image);
        return mips!=VK_NULL_HANDLE;
    };
    if(!mipped(frame.magmaGlowHalo,frame.magmaGlowMips))return false;
    frame.magmaGlowLevels=levels;
    return !colours||mipped(frame.magmaGlowColours,frame.magmaGlowColourMips);
}

const HostTarget* drawTideglassMagmaHalo(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                       const VkViewport& viewport,const HostTarget& receiver,const HostTarget& prefix,bool glow,bool colours){
    const auto& p=state.projection;
    if(!state.camera||!state.projectionLive||!(p.px>0&&p.py>0&&p.nearZ>0&&p.farZ>p.nearZ))return nullptr;
    constexpr unsigned scale=4;
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const unsigned width=std::max(1u,w/scale),height=std::max(1u,h/scale);
    const HostTarget* target;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        target=glow&&magmaGlowHalo(dev,frame,width,height,colours)?&frame.magmaGlowHalo:
            hostTarget(dev,frame,"Tideglass magma halo",width,height,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!target)return nullptr;
    float rows[10][4]{};
    tideglassViewRows(rows,state,viewport,w,h);
    rows[9][0]=1.f/width;rows[9][1]=float(scale);
    HostPass pass;
    pass.name="Tideglass magma halo";pass.target=target;
    pass.code=tideglass_magma_halo_spv;pass.bytes=sizeof tideglass_magma_halo_spv;
    colours=colours&&target==&frame.magmaGlowHalo;
    if(colours){
        pass.code=tideglass_magma_halo_fel_spv;pass.bytes=sizeof tideglass_magma_halo_fel_spv;
        pass.more[0]=&frame.magmaGlowColours;
    }
    pass.textures[0]={receiver.view};pass.textures[1]={prefix.view};
    pass.rows=rows;pass.rowCount=std::size(rows);
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    if(target==&frame.magmaGlowHalo)generateMagmaMips(dev,cb,*target,frame.magmaGlowLevels);
    if(colours)generateMagmaMips(dev,cb,frame.magmaGlowColours,frame.magmaGlowLevels);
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

bool drawTideglassMagmaShade(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const Config& config,
                            const VkViewport& viewport,const HostTarget& receiver,const HostTarget& halo,const TideglassGroundMap& ground){
    if(!config.enable||!config.lava||!state.hazeInputs)return false;
    const auto* patterns=magmaPatterns(dev,cb,frame);
    if(!patterns)return false;
    const auto* neutral=tideglassMagmaNeutral(dev,cb,frame);
    if(!neutral)return false;

    float rows[96][4]{};
    tideglassViewRows(rows,state,viewport,frame.world.key.w,frame.world.key.h);
    rows[9][0]=nlvk::liquidSeconds(config.testSeconds,GetTickCount64());
    tideglassMagmaFogRows(state,rows);
    if(ground.bed.view)NorthlightTideglass::groundFieldRows(rows,ground.origin,ground.liquid);
    // The Native shader uses the screen-measured halo at shores when terrain is absent.
    // No motion map has been captured for this pass, so agitation stays zero.
    HostPass pass;
    pass.name="Tideglass magma shade";
    pass.code=tideglass_magma_shade_spv;pass.bytes=sizeof tideglass_magma_shade_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={receiver.view};
    for(unsigned slot:{5u,6u,7u,8u})pass.textures[slot]={neutral->view,true};
    if(ground.bed.view){pass.textures[7]=ground.bed;pass.textures[8]=ground.shore;}
    constexpr auto sampled=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    using M=MagmaPatterns;
    pass.textures[9]={patterns->images[M::Cells].sampled(),true,sampled,patterns->linear};
    pass.textures[10]={patterns->images[M::Noise].sampled(),true,sampled,patterns->linear};
    pass.textures[11]={patterns->images[M::Foam].sampled(),true,sampled,patterns->linear};
    pass.textures[12]={patterns->images[M::Random].sampled(),false,sampled,patterns->point};
    pass.textures[13]={patterns->images[M::Flow].sampled(),true,sampled,patterns->linear};
    pass.textures[14]={halo.view,true};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    if(patterns->ready){
        std::lock_guard<std::mutex> guard(hostLock);
        frame.usesMagmaPatterns=true;
    }
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma shade active source=Native patterns=authored shore=%s agitation=unavailable",ground.bed.view?"ground":"screen");
    record(cb,"NORTHLIGHT_TIDEGLASS_MAGMA_SHADE");
    return true;
}

void drawTideglassMagmaGlow(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const Config& config,
                           const VkViewport& viewport,const HostTarget& receiver,const HostTarget& halo,
                           const HostTarget& water,const HostTarget& effect,const TideglassGroundMap& ground,bool fel,bool mixed){
    if(!config.enable||!config.lava||!state.hazeInputs||&halo!=&frame.magmaGlowHalo||!frame.magmaGlowMips)return;
    const auto* neutral=tideglassMagmaNeutral(dev,cb,frame);
    const auto* scene=neutral?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    if(!scene)return;
    const auto farGround=tideglassGroundMap(dev,cb,frame,state,true);

    float rows[92][4]{};
    tideglassViewRows(rows,state,viewport,frame.world.key.w,frame.world.key.h);
    tideglassMagmaFogRows(state,rows);
    rows[9][0]=1.f/halo.w;rows[9][1]=1.f/halo.h;rows[9][2]=4.f;
    rows[9][3]=.5f*viewport.height*state.projection.py;
    rows[91][0]=float(fel);rows[91][1]=float(mixed);
    if(ground.bed.view)NorthlightTideglass::groundFieldRows(rows,ground.origin,ground.liquid);
    if(farGround.bed.view){
        std::copy_n(farGround.origin,2,rows[90]);rows[90][2]=.25f/GroundMap::kArea;
    }
    HostPass pass;
    pass.name="Tideglass magma glow";pass.code=tideglass_magma_glow_spv;pass.bytes=sizeof tideglass_magma_glow_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={receiver.view};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view};
    pass.textures[3]={frame.magmaGlowMips,true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,dev->host.magmaGlowSampler};
    for(unsigned slot:{4u,5u,7u,8u})pass.textures[slot]={neutral->view,true};
    if(ground.bed.view){pass.textures[7]=ground.bed;pass.textures[8]=ground.shore;}
    if(farGround.bed.view)pass.textures[4]=farGround.bed;
    if(mixed)pass.textures[5]={frame.magmaGlowColourMips,true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,dev->host.magmaGlowSampler};
    pass.textures[6]={water.view};pass.textures[15]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma glow active source=Native shore=%s haloLevels=%u",ground.bed.view?"ground":"screen",frame.magmaGlowLevels);
    record(cb,"NORTHLIGHT_TIDEGLASS_MAGMA_GLOW");
}

const HostTarget* drawTideglassMagmaReceiver(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                           const nlvk::AoSettings& settings,const VkViewport& viewport,[[maybe_unused]] const HostTarget& replayed,
                                           const HostTarget& magma,const HostTarget& water,const HostTarget& effect,unsigned draws,bool bracket,[[maybe_unused]] bool colourBracket,
                                           const HostTarget* fel,unsigned felDraws,const TideglassGroundMap& ground){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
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
    const float rows[][4]={{float(bracket),fel?1.f:0.f,0,0}};
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={magma.view};pass.textures[1]={water.view};
    pass.textures[2]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[3]={bracket?magmaBefore->view:prefix->view};pass.textures[4]={effect.view};
    pass.textures[5]={bracket?magmaAfter->view:prefix->view};
    pass.textures[6]={fel?fel->view:magma.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS magma receiver active material=magma draws=%u prefix=verified",draws);
    if(bracket){
        static std::atomic<bool> bracketLogged{false};
        if(!bracketLogged.exchange(true))logf("TIDEGLASS magma receiver validates causal depth and projected coverage");
    }
    record(cb,fmt("NORTHLIGHT_TIDEGLASS_MAGMA_RECEIVER draws=%u",draws));
    const bool mixed=fel&&felDraws<draws;
    const auto* halo=drawTideglassMagmaHalo(dev,cb,frame,state,viewport,*target,*prefix,settings.tideglassMagmaGlow,mixed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* mode=std::getenv("NORTHLIGHT_VKLAYER_MAGMA_RECEIVER_VIEW");
    const int viewMode=mode?std::atoi(mode):0;
    const bool projectedOnly=viewMode==4;
    const bool nativeColour=viewMode==5;
    const auto* before=viewMode==3?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass,"Tideglass magma before"):nullptr;
#else
    constexpr bool projectedOnly=false,nativeColour=false;
#endif
    // A glow around magma that kept its stock look would be half an effect.
    const bool ready=halo&&settings.water&&!projectedOnly&&!nativeColour;
    const bool shaded=ready&&settings.tideglassMagmaShade&&
        drawTideglassMagmaShade(dev,cb,frame,state,settings.water->config,viewport,*target,*halo,ground);
    if(ready&&(!settings.tideglassMagmaShade||shaded)&&settings.tideglassMagmaGlow)
        drawTideglassMagmaGlow(dev,cb,frame,state,settings.water->config,viewport,*target,*halo,water,effect,ground,fel!=nullptr,mixed);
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
    return shaded?target:nullptr;
}
