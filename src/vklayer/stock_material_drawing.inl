// Bind only on a compatible one-time world secondary. Its frame row starts
// inactive and is filled after the primary has proved the viewport and camera.
VkPipeline stockMaterialDraw(Device* dev,VkCommandBuffer cb,nlvk::DrawClass cls,bool& restoreTopology){
    using namespace nlvk::stock_material;
    using C=nlvk::DrawClass;
    const auto kind=cls==C::Terrain?Terrain:cls==C::Wmo?Wall:cls==C::Detail?Grass:cls==C::Model?Model:Kind::Unknown;
    if(kind==Kind::Unknown||!(materialKindsWanted.load(std::memory_order_relaxed)&(1u<<kind))||
       boundCb!=cb||!boundEffectPipeline)return VK_NULL_HANDLE;
    const auto* replay=replayOf(cb);
    if(!replay||replay->broken||replay->activeQueries)return VK_NULL_HANDLE;
    const auto& viewport=replay->aurora.viewport;
    if(!nlvk::sceneViewport(viewport))return VK_NULL_HANDLE;
    auto& state=dev->terrainAuto;
    TerrainWeatherAutoState::Material entry;
    uint32_t offset=0;
    VkDescriptorSet atlas=VK_NULL_HANDLE;
    VkImage leaf=VK_NULL_HANDLE;
    if(kind==Model){
        const auto& binding=blobshadow::bind(dev,cb);
        atlas=binding.sets[2];
        if(!replay->set3||!atlas)return VK_NULL_HANDLE;
        std::lock_guard<std::mutex> g(objectLock);
        leaf=stockSampledImage(dev,binding,0,0,false);
    }
    const bool hidden=kind==Terrain&&terrainShadowBound(dev,boundEffectPipeline)!=boundEffectPipeline;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        const auto pipe=state.materials.find(boundEffectPipeline);
        if(pipe==state.materials.end()||pipe->second.kind!=kind||(hidden&&!pipe->second.noShadow))return VK_NULL_HANDLE;
        const bool patch=hidden?pipe->second.noShadowPatch:pipe->second.patch;
        if(patch&&pipe->second.dynamicTopology&&replay->dynamicTopology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
            return VK_NULL_HANDLE;
        const auto found=state.recordings.find(cb);
        if(found==state.recordings.end())return VK_NULL_HANDLE;
        auto& recording=found->second;
        if(!recording.once||!recording.pass||recording.materialPublished||recording.submitted||
           (recording.materialKinds&&(recording.width!=viewport.width||recording.height!=std::abs(viewport.height)))||
           !state.reserve(recording))return VK_NULL_HANDLE;
        if(kind==Model){
            if(recording.materialKinds&(1u<<Model)){
                recording.mixedAtlas|=recording.atlas!=atlas;
                recording.mixedFallback|=recording.leafFallback!=leaf;
            }
            recording.atlas=atlas;recording.leafFallback=leaf;
        }
        recording.width=viewport.width;recording.height=std::abs(viewport.height);
        recording.materialKinds|=1u<<kind;
        offset=uint32_t(state.alignment*recording.slot);
        entry=pipe->second;
        restoreTopology=patch&&entry.dynamicTopology;
    }
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,hidden?entry.noShadow:entry.pipeline);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,entry.layout,4,1,&state.set,1,&offset);
    return boundEffectPipeline;
}

template<class Draw>
void drawStockEffects(Device* dev,VkCommandBuffer cb,nlvk::DrawClass cls,const Draw& draw,
                      const char* kind="indirect",uint32_t count=0,bool terrainWeather=false){
    bool topology=false;
    VkPipeline restore=stockMaterialsStartup?stockMaterialDraw(dev,cb,cls,topology):VK_NULL_HANDLE;
    if(terrainWeather){
        const auto weather=terrainAutoDraw(dev,cb,boundEffectPipeline,restore!=VK_NULL_HANDLE);
        if(!restore)restore=weather;
    }
    if(restore){
        draw();
        restoreEffectBind(dev,cb,restore);
        if(topology)(dev->CmdSetPrimitiveTopology?dev->CmdSetPrimitiveTopology:dev->CmdSetPrimitiveTopologyEXT)
            (cb,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    }else drawWithSpellFog(dev,cb,draw,kind,count);
}

// Only the actual set-2 texture referenced by this fragment can be a canopy.
// Rebuild the table on descriptor or texture changes, never once per draw.
void stockCanopyMask(Device* dev,nlvk::stock_material::Frame& frame,VkDescriptorSet atlas,VkImage fallback){
    std::lock_guard<std::mutex> guard(objectLock);
    auto& textures=dev->skyTextures;
    const auto match=[&](VkImage image){
        const auto found=textures.images.find(image);
        return found!=textures.images.end()&&found->second.canopy;
    };
    if(atlas&&atlas!=textures.canopySet){
        textures.canopySlots.fill(0);
        const auto set=dev->blobShadow.placed.find(atlas);
        if(set!=dev->blobShadow.placed.end())for(const auto& [key,ref]:set->second){
            if(key&&key<65536&&ref&&*ref&&match(*ref))textures.canopySlots[key>>5]|=1u<<(key&31u);
        }
        textures.canopySet=atlas;
    }
    if(atlas)std::copy(textures.canopySlots.begin(),textures.canopySlots.end(),frame.canopy);
    else std::fill_n(frame.canopy,std::size(frame.canopy),0u);
    if(fallback&&match(fallback))frame.canopy[0]|=1u;
}

void publishStockMaterials(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,
                           const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,
                           const NorthlightLocalLightSelection::Selection& lamps,unsigned width,unsigned height,
                           float rain,float transmission){
    if(!settings.materials||!pass.legacySecondary||!state.camera||!state.projectionLive||!state.sky)return;
    const nlvk::CpuFamilyScope scope(nlvk::Family::Materials);
    using namespace nlvk::stock_material;
    auto& store=dev->terrainAuto;
    Frame frame{};
    const auto& q=*settings.materials;
    const unsigned source=sky.valid&&sky.sourceWeights[1]>sky.sourceWeights[0]?1u:0u;
    const float* light=sky.valid?sky.rawSourceDirections[source]:state.lightDirection;
    const float direct=std::max({state.direct[0],state.direct[1],state.direct[2]});
    const float ambient=std::max({state.ambient[0],state.ambient[1],state.ambient[2]});
    frame.materialRows(q,state.inverseView,state.position,state.projection.px,state.projection.py,
                       width,height,light,direct/std::max(.01f,direct+ambient));
    for(auto& material:frame.materials){
        const auto& projection=state.projection;
        if(projection.farZ>projection.nearZ&&projection.nearZ>0.f)
            material.geometry[3]=projection.farZ/(projection.farZ-projection.nearZ);
        else material.geometry[0]=0.f;
    }
    frame.highlights(q,sky,rain,transmission);
    const int lamp=localReflectedLamp(lamps,state.position,frame.finish[3],gpuBudgetLevel.load(std::memory_order_relaxed));
    if(lamp>=0){
        const auto& picked=lamps.sources[lamp];
        for(unsigned i=0;i<3;++i){
            frame.lamp[i]=picked.position[i]-state.position[i];
            frame.lampColor[i]=picked.diffuse[i];
        }
        frame.lamp[3]=picked.attenuationEnd;
        frame.lampColor[3]=(picked.flags&NorthlightLocalLights::Moonwell)?-1.f:1.f;
    }
    for(VkCommandBuffer cb:pass.secondaries){
        VkDescriptorSet atlas=VK_NULL_HANDLE;
        VkImage leaf=VK_NULL_HANDLE;
        uint64_t generation=0;
        unsigned kinds=0;
        {
            std::lock_guard<std::mutex> guard(store.lock);
            const auto found=store.recordings.find(cb);
            if(found==store.recordings.end())continue;
            const auto& r=found->second;
            if(!r.materialKinds||r.materialPublished||r.submitted||r.pass!=pass.rp||(r.framebuffer&&r.framebuffer!=pass.fb)||
               r.width!=float(width)||r.height!=float(height)||r.slot==TerrainWeatherAutoState::NoSlot)continue;
            generation=r.generation;kinds=r.materialKinds;
            if(!r.mixedAtlas)atlas=r.atlas;
            if(!r.mixedFallback)leaf=r.leafFallback;
        }
        if(kinds&(1u<<Model))stockCanopyMask(dev,frame,atlas,leaf);
        unsigned first=0;
        {
            std::lock_guard<std::mutex> guard(store.lock);
            const auto found=store.recordings.find(cb);
            if(found==store.recordings.end()||found->second.generation!=generation||found->second.submitted||
               found->second.materialPublished)continue;
            auto& r=found->second;
            // Keep submit-time precipitation independent of the material snapshot.
            constexpr size_t begin=offsetof(Frame,materials);
            const auto end=(kinds&(1u<<Model))?sizeof(Frame):offsetof(Frame,canopy);
            std::memcpy(store.mapped+r.slot*store.alignment+begin,reinterpret_cast<const unsigned char*>(&frame)+begin,end-begin);
            r.materialPublished=true;
            first=kinds&~store.materialReported;store.materialReported|=kinds;
        }
        if(first)logf("MATERIALS active terrain=%u walls=%u grass=%u models=%u size=%ux%u",
                      kinds&1,(kinds>>1)&1,(kinds>>2)&1,(kinds>>3)&1,width,height);
    }
}
