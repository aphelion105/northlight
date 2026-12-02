#include "PointLightingCatalogueShadow_frag.h"
#include "static_sun_mapPointAtlas_vert.h"
#include "static_sun_map_frag.h"

std::shared_ptr<const DeviceArena> cataloguePointCasters(Device* dev,const nlvk::CataloguePointCasters::Key& wanted){
    constexpr uint32_t FaceLimit=16384;
    constexpr uint64_t ByteLimit=8ull*1024*1024;
    bool wait=false;
    uint32_t faceLimit=FaceLimit;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW")){
        wait=true;
        if(!std::strcmp(fixture,"budget"))faceLimit=1;
    }
#endif
    std::lock_guard<std::mutex> guard(hostLock);
    auto& cache=dev->cataloguePointCasters;
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    const uint64_t now=GetTickCount64();
    auto poll=[&]{
        if(!cache.pending.valid()||cache.pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        std::string reason="cache build failed";
        try {
            auto built=cache.pending.get();
            if(!(cache.pendingKey==wanted))return;
            reason=std::move(built.rejection);
            if(cache.retiring.expired()&&!built.arena.words.empty()){
                if(auto uploaded=uploadStaticMirror(dev,built.arena)){
                    cache.residentKey=wanted;
                    cache.retiring=cache.resident;
                    cache.resident=std::move(uploaded);
                    logf("CATALOGUEPOINTSHADOW caster cache ready map=%s id=%llu triangles=%u bytes=%llu",wanted.map.c_str(),
                         (unsigned long long)wanted.source,cache.resident->faceCount,(unsigned long long)cache.resident->bytes);
                    return;
                }
                reason="caster upload failed";
            }
        }catch(const std::exception&){}
        if(!(cache.rejectedKey==wanted))
            logf("CATALOGUEPOINTSHADOW caster cache rejected map=%s id=%llu reason=%s",wanted.map.c_str(),
                 (unsigned long long)wanted.source,reason.empty()?"no usable casters":reason.c_str());
        cache.rejectedKey=wanted;
        cache.retryAt=now+3000;
    };
    poll();
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    if(!cache.pending.valid()&&cache.retiring.expired()&&(!(cache.rejectedKey==wanted)||now>=cache.retryAt)){
        try {
            if(!cache.cache)cache.cache=std::make_shared<NorthlightGI::LocalSceneCache>(
                NorthlightGI::LocalSceneCache::Limits{ByteLimit});
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            const Location here{wanted.map,{wanted.pose[0],wanted.pose[1],wanted.pose[2]}};
            // The receiver normal and depth comparison use a 0.065-yard bias.
            const float radius=wanted.pose[3]+.125f;
            const NorthlightGI::Vec3 extent(radius,radius,radius);
            cache.pendingKey=wanted;
            cache.pending=std::async(std::launch::async,[root,here,extent,faceLimit,geometry=cache.cache]{
                nlvk::CataloguePointCasters::Build built;
                built.arena=buildStaticMirror(root,here,*geometry,extent,true,faceLimit,ByteLimit,&built.rejection);
                return built;
            });
            if(wait){cache.pending.wait();poll();}
        }catch(const std::exception&){}
    }
    return cache.resident&&cache.residentKey==wanted?cache.resident:nullptr;
}

const HostTarget* drawCataloguePointShadow(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                          const NorthlightLocalLightSelection::Selection& selected,float maxDistance,unsigned& source){
    if(!dev->staticSunFormat||!frame.regs||frame.world.key.owner!=cb)return nullptr;
    source=0;
    for(;source<selected.count;++source){
        const auto& lamp=selected.sources[source];
        if(!(lamp.flags&NorthlightLocalLights::CastShadow)||(lamp.flags&NorthlightLocalLights::Flash)||
           !(lamp.attenuationEnd>.15f&&lamp.attenuationEnd<=96.f))continue;
        float distance2=0;
        for(unsigned axis=0;axis<3;++axis){
            const float delta=lamp.position[axis]-state.position[axis];
            distance2+=delta*delta;
        }
        if(distance2<=maxDistance*maxDistance)break;
    }
    if(source==selected.count){
        if(!dev->cataloguePointCasters.noEligible.exchange(true))
            logf("CATALOGUEPOINTSHADOW no eligible source map=%s count=%u distance=%.0f",state.map,selected.count,maxDistance);
        return nullptr;
    }
    const auto casters=cataloguePointCasters(dev,{state.map,selected.sources[source].sourceId,selected.position[source]});
    if(!casters||!casters->faceCount)return nullptr;

    // Bank zero follows the Native sampler's six adjacent 128-square tiles.
    constexpr unsigned Side=128,Faces=6;
    HostPass pass;
    pass.name="catalogue point atlas";
    pass.code=static_sun_map_frag_spv;pass.bytes=sizeof static_sun_map_frag_spv;
    pass.vertexCode=static_sun_mapPointAtlas_vert_spv;pass.vertexBytes=sizeof static_sun_mapPointAtlas_vert_spv;
    pass.vertexCount=casters->faceCount*3;pass.clearTarget=true;
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,VK_COLOR_COMPONENT_R_BIT};
    float rows[1][4];
    std::copy_n(selected.position[source].data(),4,rows[0]);
    pass.rows=rows;pass.rowCount=1;
    HostDrawState draw;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        pass.target=hostTarget(dev,frame,"catalogue point atlas",Side*Faces,Side,VK_FORMAT_R32_SFLOAT);
        pass.extraLayout=dev->host.staticMirror.pipelineLayout;pass.extraSet=casters->set;
        if(!pass.target||!hostPrepareDraw(dev,frame,pass,draw))return nullptr;
        try {
            auto& pins=frame.staticMirrorPins;
            if(std::find(pins.begin(),pins.end(),casters)==pins.end())pins.push_back(casters);
        }catch(const std::bad_alloc&){return nullptr;}
    }

    HostStage timing(dev,cb,pass.name);
    hostRecordRows(dev,cb,frame,pass);
    const VkClearValue clear{};
    const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,nullptr,draw.pass,draw.framebuffer,
                                      {{0,0},{Side*Faces,Side}},1,&clear};
    dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.pipeline);
    const VkDescriptorSet sets[]={draw.set,pass.extraSet};
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pass.extraLayout,0,2,sets,0,nullptr);
    for(unsigned face=0;face<Faces;++face){
        const VkViewport viewport{float(Side*face),0,Side,Side,0,1};
        const VkRect2D bounds{{int32_t(Side*face),0},{Side,Side}};
        dev->CmdSetViewport(cb,0,1,&viewport);
        dev->CmdSetScissor(cb,0,1,&bounds);
        dev->CmdDraw(cb,pass.vertexCount,1,0,face);
    }
    dev->CmdEndRenderPass(cb);
    return pass.target;
}
