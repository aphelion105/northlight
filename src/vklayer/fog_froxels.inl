// fogParity's imported-fog volume through the froxel atlas, the layer's side of the Native patch's
// DrawImportedAtmosphereFroxels / IntegrateAtmosphereHistory (VulkanEffects.cpp). A froxel is one cell of the view volume cut
// into 16x16-pixel columns by 64 depth slices; the atlas stores each column's slices as an 8x8 tile grid in one RGBA16F image.
//
// The three images never change addresses. Only the slot index in the
// recording changes. Submission publishes it together with its camera.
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

// Under hostLock. A single image supports a current build. A partial
// allocation keeps the good images and retries only the missing slots.
void froxelStorage(Device* dev,HostHistoryImages& bank,uint32_t w,uint32_t h,bool history){
    auto& retry=bank.froxelRetry;
    if(retry.delay&&retry.waiting(GetTickCount64()))return;
    for(unsigned i=0;i<(history?3u:1u);++i){
        auto& image=bank.froxels[i];
        if(image.view)continue;
        if(!hostImage(dev,w,h,VK_FORMAT_R16G16B16A16_SFLOAT,image,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_SAMPLED_BIT)){
            hostFreeImage(dev,image);
            retry.fail(GetTickCount64());
            return;
        }
    }
    if(history)retry={};
}

bool drawFroxelVolume(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostPass& volumePass,const HostTarget& volume,
                      const FroxelFog& fog,uint64_t frame){
    namespace froxel=NorthlightAtmosphereFroxels;
    static const FroxelCode build[4]={froxelCode(AtmosphereFroxelCompute_comp_spv),froxelCode(AtmosphereFroxelComputeTerrain_comp_spv),
                                      froxelCode(AtmosphereFroxelComputeNoise_comp_spv),froxelCode(AtmosphereFroxelComputeTerrainNoise_comp_spv)};
    static const FroxelCode inject[4]={froxelCode(AtmosphereFroxelInjectCompute_comp_spv),froxelCode(AtmosphereFroxelInjectComputeTerrain_comp_spv),
                                       froxelCode(AtmosphereFroxelInjectComputeNoise_comp_spv),froxelCode(AtmosphereFroxelInjectComputeTerrainNoise_comp_spv)};
    if(!dev->host.compute.storageImages||f.world.key.owner!=cb)return false;
    const uint32_t width=f.world.key.w,height=f.world.key.h;
    const unsigned columns=froxel::columns(width),rows=froxel::rows(height);
    const unsigned w=froxel::atlasWidth(width),h=froxel::atlasHeight(height);
    auto* recording=temporalRecording(dev,cb,f,frame);
    auto* bank=recording?hostHistoryBank(dev,f,volume.w,volume.h):nullptr;
    const HostTarget* result=nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(bank){
            froxelStorage(dev,*bank,w,h,fog.allowHistory);
            if(bank->froxels[0].view)result=&bank->froxels[0];
        }else{
            result=hostTarget(dev,f,"current froxels",w,h,VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_USAGE_STORAGE_BIT);
        }
    }
    if(!result)return false;
    const bool history=bank&&fog.allowHistory&&bank->froxels[2].view;
    if(recording&&!history)recording->froxels.admission.valid=false;
    const float (*camera)[4]=volumePass.rows;
    // The volume does not depend on receiver depth; texture 1 (the world depth) only holds a valid view.
    HostCompute base;
    std::copy(std::begin(volumePass.textures),std::end(volumePass.textures),std::begin(base.textures));
    base.rows=volumePass.rows;base.rowCount=volumePass.rowCount;
    base.groups[0]=(columns+7)/8;base.groups[1]=(rows+7)/8;

    bool reprojected=false,integrated=false;
    unsigned produced=0;
    if(history){
        auto& atlas=recording->froxels;
        if(atlas.bank!=bank->id||atlas.variant!=fog.variant)atlas.admission.valid=false;
        const auto* slots=bank->froxels;
        const unsigned previous=atlas.slot,injected=(previous+1)%3,spare=(previous+2)%3;
        float displacement[3];
        // admit consumes only this recording's proposal. A discarded
        // recording cannot invalidate or advance the submitted camera.
        const bool admitted=NorthlightAtmosphereFroxels::admit(atlas.admission,camera,frame,fog.map,fog.region,
                                                                fog.lightingMode,displacement);
        HostCompute step=base;
        step.name="atmosphere froxel inject";step.code=inject[fog.variant].code;step.bytes=inject[fog.variant].bytes;
        step.image=&slots[injected];
        integrated=hostDispatch(dev,cb,f,step,nlvk::Family::Fog);
        if(integrated&&admitted){
            float reprojection[7][4];
            NorthlightAtmosphereFroxels::reprojectRows(atlas.admission,camera,displacement,reprojection);
            HostCompute temporal;
            temporal.name="atmosphere froxel reproject";
            temporal.code=AtmosphereFroxelReprojectCompute_comp_spv;temporal.bytes=sizeof AtmosphereFroxelReprojectCompute_comp_spv;
            temporal.image=&slots[spare];
            temporal.textures[0]={slots[injected].view};
            temporal.textures[1]={slots[previous].view,true};
            temporal.rows=reprojection;temporal.rowCount=std::size(reprojection);
            temporal.groups[0]=base.groups[0];temporal.groups[1]=base.groups[1];temporal.groups[2]=froxel::Slices;
            integrated=hostDispatch(dev,cb,f,temporal,nlvk::Family::Fog);
            reprojected=integrated;
        }
        if(integrated){
            produced=reprojected?spare:injected;
            result=&slots[reprojected?previous:spare];
            const float range[1][4]={{camera[froxel::RangeRow][3]}};
            HostCompute prefix;
            prefix.name="atmosphere froxel prefix";
            prefix.code=AtmosphereFroxelPrefixCompute_comp_spv;prefix.bytes=sizeof AtmosphereFroxelPrefixCompute_comp_spv;
            prefix.image=result;
            prefix.textures[0]={slots[produced].view};
            prefix.rows=range;prefix.rowCount=1;
            prefix.groups[0]=base.groups[0];prefix.groups[1]=base.groups[1];
            integrated=hostDispatch(dev,cb,f,prefix,nlvk::Family::Fog);
        }
    }
    if(!integrated){
        reprojected=false;
        HostCompute single=base;
        single.name="atmosphere froxel build";single.code=build[fog.variant].code;single.bytes=build[fog.variant].bytes;
        single.image=result;
        if(!hostDispatch(dev,cb,f,single,nlvk::Family::Fog))return false;
    }

    HostPass resolve;
    resolve.name="atmosphere froxel resolve";
    resolve.code=AtmosphereFroxelResolve_frag_spv;resolve.bytes=sizeof AtmosphereFroxelResolve_frag_spv;
    resolve.target=&volume;
    resolve.rows=volumePass.rows;resolve.rowCount=volumePass.rowCount;
    resolve.textures[0]={result->view,true};
    resolve.textures[1]=volumePass.textures[1];
    if(!hostDraw(dev,cb,f,resolve,nlvk::Family::Fog))return false;
    if(integrated){
        auto& atlas=recording->froxels;
        recording->lastBank=bank->id;
        atlas.slot=produced;atlas.bank=bank->id;atlas.variant=fog.variant;
        NorthlightAtmosphereFroxels::record(atlas.admission,camera,frame,fog.map,fog.region,fog.lightingMode);
    }
    const int key=reprojected?2:integrated?1:0;
    if(bank&&bank->froxelLogKey!=key){
        bank->froxelLogKey=key;
        logf("FOGFROXELS active map=%s history=%d",fog.mapName,reprojected?1:0);
    }
    return true;
}
