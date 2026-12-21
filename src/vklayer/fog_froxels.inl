// fogParity's imported-fog volume through the froxel atlas, the layer's side of the Native patch's
// DrawImportedAtmosphereFroxels / IntegrateAtmosphereHistory (VulkanEffects.cpp). A froxel is one cell of the view volume cut
// into 16x16-pixel columns by 64 depth slices; the atlas stores each column's slices as an 8x8 tile grid in one RGBA16F image.
//
// Per frame, with images P (prefix), I (injected) and H (history):
//   inject -> I; admitted: reproject(I, H) -> P, swap(P, H); else swap(I, H); prefix(H) -> P; resolve(P) -> the volume target.
// With no history (budget level 3 and up, or a resource or shader failure) one build dispatch writes P directly.
// A false return means nothing is drawn into the volume and the caller raymarches it as before.
//
// Shared with the Native patch through src/sky/atmosphere_froxels.h: the grid, the admission rule, the reprojection rows.

struct FroxelFog {
    unsigned variant=0;          // (terrain field ? 1 : 0) | (noise ? 2 : 0): the shader family the volume pass uses
    uintptr_t region=0;          // the published regional field; the terrain image view alternates per HostFrame
    int32_t map=0;               // the map name's hash
    unsigned lightingMode=0;     // (shafts ? 1 : 0) | (static sun shadows ? 2 : 0)
    bool allowHistory=true;      // nlvk::fogFroxelHistory(budget level)
    const char* mapName="";
};

struct FroxelCode {const uint32_t* code;size_t bytes;};
template<size_t N> FroxelCode froxelCode(const uint32_t (&code)[N]){return {code,sizeof code};}

// Under hostLock. The atlas images at this size; a new size retires the old ones (kept until the device goes, as the light
// history keeps its own) and drops the history. False when the prefix image cannot exist.
bool froxelStorage(Device* dev,uint32_t width,uint32_t height,bool history){
    auto& atlas=dev->host.froxels;
    if(atlas.w!=width||atlas.h!=height){
        for(auto* image:{&atlas.prefix,&atlas.injected,&atlas.history}){
            if(image->target.view)atlas.retired.push_back(*image);
            *image=HostStorage{};
        }
        atlas.w=width;atlas.h=height;
        atlas.admission.valid=false;
        atlas.historyUnavailable=false;
    }
    if(!atlas.prefix.target.view&&!hostCreateStorage(dev,atlas.prefix,width,height))return false;
    if(!history||atlas.historyUnavailable)return true;
    if((!atlas.injected.target.view&&!hostCreateStorage(dev,atlas.injected,width,height))||
       (!atlas.history.target.view&&!hostCreateStorage(dev,atlas.history,width,height))){
        hostFreeStorage(dev,atlas.injected);
        hostFreeStorage(dev,atlas.history);
        atlas.historyUnavailable=true;
    }
    return true;
}

bool drawFroxelVolume(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostPass& volumePass,const HostTarget& volume,
                      const FroxelFog& fog,uint64_t frame){
    namespace froxel=NorthlightAtmosphereFroxels;
    static const FroxelCode build[4]={froxelCode(AtmosphereFroxelCompute_comp_spv),froxelCode(AtmosphereFroxelComputeTerrain_comp_spv),
                                      froxelCode(AtmosphereFroxelComputeNoise_comp_spv),froxelCode(AtmosphereFroxelComputeTerrainNoise_comp_spv)};
    static const FroxelCode inject[4]={froxelCode(AtmosphereFroxelInjectCompute_comp_spv),froxelCode(AtmosphereFroxelInjectComputeTerrain_comp_spv),
                                       froxelCode(AtmosphereFroxelInjectComputeNoise_comp_spv),froxelCode(AtmosphereFroxelInjectComputeTerrainNoise_comp_spv)};
    auto& atlas=dev->host.froxels;
    const uint32_t width=f.world.key.w,height=f.world.key.h;
    const unsigned columns=froxel::columns(width),rows=froxel::rows(height);
    bool history=fog.allowHistory,confirmed=false;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!dev->host.compute.storageImages||!froxelStorage(dev,froxel::atlasWidth(width),froxel::atlasHeight(height),history))return false;
        history=history&&!atlas.historyUnavailable;
        confirmed=history&&hostStorageConfirmed(dev,atlas.history);
    }
    const float (*camera)[4]=volumePass.rows;
    // The volume does not depend on receiver depth; texture 1 (the world depth) only holds a valid view.
    HostCompute base;
    std::copy(std::begin(volumePass.textures),std::end(volumePass.textures),std::begin(base.textures));
    base.rows=volumePass.rows;base.rowCount=volumePass.rowCount;
    base.groups[0]=(columns+7)/8;base.groups[1]=(rows+7)/8;

    bool reprojected=false,integrated=false;
    if(history){
        float displacement[3];
        const unsigned lightingMode=fog.lightingMode;
        // admit consumes the history; the GPU must also have written the image before a recording reads it.
        const bool admitted=NorthlightAtmosphereFroxels::admit(atlas.admission,camera,frame,fog.map,fog.region,lightingMode,displacement)&&confirmed;
        HostCompute step=base;
        step.name="atmosphere froxel inject";step.code=inject[fog.variant].code;step.bytes=inject[fog.variant].bytes;
        step.image=&atlas.injected;
        integrated=hostDispatch(dev,cb,f,step,nlvk::Family::Fog);
        if(integrated&&admitted){
            float reprojection[7][4];
            NorthlightAtmosphereFroxels::reprojectRows(atlas.admission,camera,displacement,reprojection);
            HostCompute temporal;
            temporal.name="atmosphere froxel reproject";
            temporal.code=AtmosphereFroxelReprojectCompute_comp_spv;temporal.bytes=sizeof AtmosphereFroxelReprojectCompute_comp_spv;
            temporal.image=&atlas.prefix;
            temporal.textures[0]={atlas.injected.target.view};
            temporal.textures[1]={atlas.history.target.view,true};
            temporal.rows=reprojection;temporal.rowCount=std::size(reprojection);
            temporal.groups[0]=base.groups[0];temporal.groups[1]=base.groups[1];temporal.groups[2]=froxel::Slices;
            integrated=hostDispatch(dev,cb,f,temporal,nlvk::Family::Fog);
            if(integrated){std::swap(atlas.prefix,atlas.history);reprojected=true;}
        }else if(integrated)std::swap(atlas.injected,atlas.history);
        if(integrated){
            const float range[1][4]={{camera[froxel::RangeRow][3]}};
            HostCompute prefix;
            prefix.name="atmosphere froxel prefix";
            prefix.code=AtmosphereFroxelPrefixCompute_comp_spv;prefix.bytes=sizeof AtmosphereFroxelPrefixCompute_comp_spv;
            prefix.image=&atlas.prefix;
            prefix.textures[0]={atlas.history.target.view};
            prefix.rows=range;prefix.rowCount=1;
            prefix.groups[0]=base.groups[0];prefix.groups[1]=base.groups[1];
            integrated=hostDispatch(dev,cb,f,prefix,nlvk::Family::Fog);
        }
        if(integrated)NorthlightAtmosphereFroxels::record(atlas.admission,camera,frame,fog.map,fog.region,lightingMode);
        else{
            // A pipeline or descriptor failure: build without history from here on (until the atlas is recreated).
            atlas.historyUnavailable=true;
            logf("FOGFROXELS history unavailable map=%s: building every frame",fog.mapName);
        }
    }
    if(!integrated){
        atlas.admission.valid=false;
        HostCompute single=base;
        single.name="atmosphere froxel build";single.code=build[fog.variant].code;single.bytes=build[fog.variant].bytes;
        single.image=&atlas.prefix;
        if(!hostDispatch(dev,cb,f,single,nlvk::Family::Fog))return false;
    }

    HostPass resolve;
    resolve.name="atmosphere froxel resolve";
    resolve.code=AtmosphereFroxelResolve_frag_spv;resolve.bytes=sizeof AtmosphereFroxelResolve_frag_spv;
    resolve.target=&volume;
    resolve.rows=volumePass.rows;resolve.rowCount=volumePass.rowCount;
    resolve.textures[0]={atlas.prefix.target.view,true};
    resolve.textures[1]=volumePass.textures[1];
    if(!hostDraw(dev,cb,f,resolve,nlvk::Family::Fog)){atlas.admission.valid=false;return false;}
    const int key=reprojected?2:history?1:0;
    if(atlas.logKey!=key){
        atlas.logKey=key;
        logf("FOGFROXELS active map=%s history=%d",fog.mapName,reprojected?1:0);
    }
    return true;
}
