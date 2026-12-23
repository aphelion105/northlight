#include "tideglass_liquid_medium_frag.h"

struct TideglassLiquids {
    const HostTarget* waterSlime=nullptr;   // r: water, g: slime
    const HostTarget* magma=nullptr;
    const HostTarget* other=nullptr;        // every visible liquid except magma
};

// Null until the archive has loaded this map. The last window stays in use while the next one loads.
std::shared_ptr<const NorthlightLiquidArchive::LiquidMedia> tideglassLiquidMedia(Device* dev,const nlvk::FrameState& state){
    using NorthlightLiquidArchive::LiquidMedia;
    if(!state.camera||!state.map[0])return {};
    std::lock_guard<std::mutex> guard(hostLock);
    auto& media=dev->host.underwaterArchive.media;
    if(media.map!=state.map){media.map=state.map;media.ready.reset();media.source.reset();}
    const auto poll=[&]{
        if(auto* archive=tideglassLiquidArchive(dev)){
            float submerged=0;
            archive->sample(state.map,state.position,submerged);
            if(archive->window.cells&&archive->window.cells!=media.source&&!media.pending.valid()){
                media.source=archive->window.cells;media.pendingMap=media.map;
                try {
                    media.pending=std::async(std::launch::async,[cells=media.source]{
                        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                        return LiquidMedia::build(*cells);
                    });
                } catch(const std::exception&){}
            }
        }
        if(media.pending.valid()&&media.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try {
                auto built=media.pending.get();
                if(media.pendingMap==media.map)media.ready=std::move(built);
            } catch(const std::exception&){}
        }
    };
    poll();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* wait=std::getenv("NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT"))
        for(const auto end=GetTickCount64()+std::strtoull(wait,nullptr,10);!media.ready&&GetTickCount64()<end;poll())Sleep(1);
#endif
    return media.ready;
}

bool drawTideglassLiquids(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const VkViewport& viewport,
                          const std::shared_ptr<const NorthlightLiquidArchive::LiquidMedia>& media,
                          const HostTarget& visibleWater,const HostTarget* visibleMagma,bool projected,TideglassLiquids& liquids){
    using NorthlightLiquidArchive::LiquidMedia;
    const auto& p=state.projection;
    if(frame.world.key.owner!=cb||!state.projectionLive||!(p.px>0&&p.py>0&&p.nearZ>0&&p.farZ>p.nearZ))return false;
    const auto w=frame.world.key.w,h=frame.world.key.h;
    auto& upload=frame.liquidMedia;
    const HostTarget *magmaBefore=nullptr,*magmaAfter=nullptr;
    projected=projected&&visibleMagma;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(projected)for(const auto& [name,image]:frame.targets){
            if(std::strcmp(name,MagmaDepthBefore)==0)magmaBefore=&image;
            else if(std::strcmp(name,MagmaDepthAfter)==0)magmaAfter=&image;
        }
        if(projected&&(!magmaBefore||!magmaAfter))return false;
        if(upload.source!=media){
            const auto* bytes=reinterpret_cast<const uint8_t*>(media->texels.data());
            if(!upload.texture.tried){
                if(!hostCreateImmutable(dev,upload.texture,&bytes,1,LiquidMedia::Width,LiquidMedia::Side,1,
                                        VK_FORMAT_R32G32B32A32_SFLOAT,16,false))return false;
            }else{
                // The frame belongs to this command buffer, so its earlier copy has finished.
                void* staging=nullptr;
                const auto size=media->texels.size()*sizeof media->texels[0];
                if(!upload.texture.usable||dev->MapMemory(dev->handle,upload.texture.memory,0,size,0,&staging)!=VK_SUCCESS)return false;
                std::memcpy(staging,bytes,size);
                dev->UnmapMemory(dev->handle,upload.texture.memory);
                if(dev->ResetEvent(dev->handle,upload.texture.uploaded)!=VK_SUCCESS)return false;
                upload.texture.resident=false;
            }
            upload.source=media;
        }
        liquids.waterSlime=hostTarget(dev,frame,"Tideglass water and slime",w,h,VK_FORMAT_R8G8_UNORM);
        liquids.magma=hostTarget(dev,frame,"Tideglass magma",w,h,VK_FORMAT_R8_UNORM);
        liquids.other=hostTarget(dev,frame,"Tideglass other liquids",w,h,VK_FORMAT_R8_UNORM);
    }
    if(!liquids.waterSlime||!liquids.magma||!liquids.other)return false;
    auto ranges=hostImmutableTexture(dev,cb,upload.texture,nlvk::Family::Tideglass,"Tideglass liquid ranges upload");
    if(!ranges.view)return false;
    ranges.linear=false;

    float rows[11][4]{};
    tideglassViewRows(rows,state,viewport,w,h);
    rows[9][0]=float(media->startX);rows[9][1]=float(media->startY);rows[9][2]=float(LiquidMedia::Side);rows[9][3]=!visibleMagma?0.f:projected?2.f:1.f;
    rows[10][0]=float(LiquidMedia::Zero);rows[10][1]=float(1/LiquidMedia::Unit);
    rows[10][2]=.05f;rows[10][3]=2e-7f/p.nearZ;
    HostPass pass;
    pass.name="Tideglass liquid medium";pass.code=tideglass_liquid_medium_frag_spv;pass.bytes=sizeof tideglass_liquid_medium_frag_spv;
    pass.target=liquids.waterSlime;pass.more[0]=liquids.magma;pass.more[1]=liquids.other;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={visibleWater.view};pass.textures[1]={(visibleMagma?visibleMagma:&visibleWater)->view};
    pass.textures[2]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[3]=ranges;
    pass.textures[4]={(projected?magmaBefore:&visibleWater)->view};pass.textures[5]={(projected?magmaAfter:&visibleWater)->view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS liquid medium active map=%s slime=%d magma=%d",state.map,int(media->slime),int(media->magma));
    record(cb,"NORTHLIGHT_TIDEGLASS_LIQUID_MEDIUM");
    return true;
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "tideglass_liquid_medium_view_frag.h"
void inspectTideglassLiquids(Device* dev,VkCommandBuffer cb,HostFrame& frame,const TideglassLiquids& liquids){
    if(!std::getenv("NORTHLIGHT_TEST_LIQUID_MEDIUM_VIEW"))return;
    HostPass view;
    view.name="Tideglass liquid medium view";
    view.code=tideglass_liquid_medium_view_frag_spv;view.bytes=sizeof tideglass_liquid_medium_view_frag_spv;
    view.textures[0]={liquids.waterSlime->view};view.textures[1]={liquids.magma->view};view.textures[2]={liquids.other->view};
    view.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    hostDraw(dev,cb,frame,view,nlvk::Family::Tideglass);
}
#endif
