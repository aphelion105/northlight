// The same queues and poisoned images as the screen-space passes. Only
// dispatch and draw are simulated. The atlas pass sequence is production.
uint32_t AtmosphereFroxelCompute_comp_spv[1],AtmosphereFroxelComputeTerrain_comp_spv[1];
uint32_t AtmosphereFroxelComputeNoise_comp_spv[1],AtmosphereFroxelComputeTerrainNoise_comp_spv[1];
uint32_t AtmosphereFroxelInjectCompute_comp_spv[1],AtmosphereFroxelInjectComputeTerrain_comp_spv[1];
uint32_t AtmosphereFroxelInjectComputeNoise_comp_spv[1],AtmosphereFroxelInjectComputeTerrainNoise_comp_spv[1];
uint32_t AtmosphereFroxelReprojectCompute_comp_spv[1],AtmosphereFroxelPrefixCompute_comp_spv[1];
uint32_t AtmosphereFroxelResolve_frag_spv[1];

#include "temporal_compute.inc"
bool computeRecovery(){
    Device layouts;
    layouts.failLayout=true;
    assert(!hostComputeInit(&layouts)&&layouts.layouts==layouts.destroyedLayouts);
    layouts.failLayout=false;
    assert(!hostComputeInit(&layouts)&&layouts.layouts==1);
    clockMs+=1000;
    const bool layout=hostComputeInit(&layouts)&&layouts.layouts==2;
    Device d;
    assert(hostComputeInit(&d));
    HostCompute prefix;
    prefix.code=AtmosphereFroxelPrefixCompute_comp_spv;prefix.bytes=sizeof AtmosphereFroxelPrefixCompute_comp_spv;
    d.pipelineFailure=VK_ERROR_OUT_OF_DEVICE_MEMORY;
    assert(!hostComputePipeline(&d,prefix));
    d.pipelineFailure=VK_SUCCESS;
    for(unsigned i=0;i<60;++i)assert(!hostComputePipeline(&d,prefix)&&d.pipelines==1);
    HostCompute single=prefix;
    single.code=AtmosphereFroxelCompute_comp_spv;
    assert(hostComputePipeline(&d,single)&&d.pipelines==2);
    clockMs+=1000;
    const bool pipeline=hostComputePipeline(&d,prefix)&&d.pipelines==3&&d.host.compute.pipelines.size()==2;
    HostCompute step=prefix;
    step.code=AtmosphereFroxelInjectCompute_comp_spv;
    d.failModule=true;
    assert(!hostComputePipeline(&d,step)&&d.modules==3);
    d.failModule=false;
    clockMs+=1000;
    const bool shader=hostComputePipeline(&d,step)&&d.modules==4&&d.host.compute.pipelines.size()==3;
    HostCompute unsupported=prefix;
    unsupported.code=AtmosphereFroxelReprojectCompute_comp_spv;
    d.pipelineFailure=VK_ERROR_FEATURE_NOT_PRESENT;
    assert(!hostComputePipeline(&d,unsupported));
    const unsigned attempts=d.pipelines;
    d.pipelineFailure=VK_SUCCESS;
    clockMs+=60000;
    assert(!hostComputePipeline(&d,unsupported)&&d.pipelines==attempts);
    assert(hostComputePipeline(&d,single)&&d.pipelines==attempts);
    std::fprintf(stderr,"Compute recovery layout=%d pipeline=%d shader=%d\n",layout,pipeline,shader);
    return layout&&pipeline&&shader;
}

bool hostDispatch(Device* d,VkCommandBuffer cb,HostFrame& f,const HostCompute& c,nlvk::Family){
    namespace grid=NorthlightAtmosphereFroxels;
    auto& r=d->records[cb];
    const auto& output=*c.image;
    assert(output.w==grid::atlasWidth(f.world.key.w)&&output.h==grid::atlasHeight(f.world.key.h));
    for(auto& texture:c.textures){
        if(texture.view<100)continue;
        if(!d->executed.count(texture.view)&&!r.writes.count(texture.view))r.poisoned=true;
        assert(texture.view!=output.view);
    }
    if(!std::strcmp(c.name,"atmosphere froxel prefix")){
        if(d->failPrefix)return false;
        r.prefixInput=c.textures[0].view;
    }else if(!std::strcmp(c.name,"atmosphere froxel reproject")){
        ++r.reprojections;
        r.readHistory=c.textures[1].view;
        assert(r.writes.count(c.textures[0].view));
    }else if(!std::strcmp(c.name,"atmosphere froxel inject"))++r.injects;
    else ++r.builds;
    r.writes.insert(output.view);
    return true;
}

#include "fog_froxels.inl"

template<class Scene> bool froxelCases(VkCommandBuffer a,VkCommandBuffer b){
    Scene w;
    FroxelFog fog;
    auto record=[&](Scene& scene,VkCommandBuffer cb,uint64_t serial){
        auto& frame=cb==a?scene.fa:scene.fb;
        frame.world.key.owner=cb;
        HostPass pass;
        float rows[42][4]{};
        rows[NorthlightAtmosphereFroxels::EyeRow][0]=float(serial);
        pass.rows=rows;pass.rowCount=42;
        auto output=volume;
        output.w=frame.world.key.w/2;output.h=frame.world.key.h/2;
        const bool ok=drawFroxelVolume(&scene.d,cb,frame,pass,output,fog,serial);
        assert(ok!=scene.d.failResolve);
        auto r=scene.d.records.at(cb);
        assert(!r.poisoned&&r.resolves==unsigned(ok));
        return r;
    };
    // Warm up all three images. Even an old successful write must not
    // authorize a reader of a newer discarded camera and image pair.
    const auto first=record(w,a,1);
    assert(first.injects&&!first.reprojections);
    w.submit(a);
    const auto second=record(w,b,2);
    assert(second.reprojections&&second.readHistory==first.prefixInput);
    w.submit(b);
    record(w,a,3);w.submit(a);
    record(w,b,4);w.discard(b);
    const auto after=record(w,a,5);
    const bool discarded=!after.reprojections&&after.injects;
    w.submit(a);
    w.d.failPrefix=true;
    const auto fallback=record(w,b,6);
    assert(fallback.builds&&fallback.resolves);
    w.submit(b);
    w.d.failPrefix=false;
    const auto seed=record(w,a,7);
    w.submit(a);
    const auto recovered=record(w,b,8);
    const bool retry=seed.injects&&!seed.reprojections&&recovered.reprojections&&recovered.readHistory==seed.prefixInput;
    w.submit(b);
    w.d.failResolve=true;
    record(w,a,9);w.submit(a);
    w.d.failResolve=false;
    assert(!record(w,b,10).reprojections);w.submit(b);
    fog.variant=2;
    assert(!record(w,a,11).reprojections);w.submit(a);
    fog.allowHistory=false;
    assert(record(w,b,12).builds);w.submit(b);
    fog.allowHistory=true;
    assert(!record(w,a,13).reprojections);w.submit(a);
    const auto pending=record(w,b,14);
    w.submit(b,q1,true);
    const auto local=record(w,a,15);
    assert(local.builds&&!local.reprojections&&local.atlas!=pending.atlas&&local.atlas!=pending.prefixInput);
    w.submit(a);
    w.submit(b);
    assert(!record(w,a,16).reprojections);w.submit(a);

    Scene partial;
    partial.d.failImageAt=3;
    assert(record(partial,a,1).builds&&partial.d.imageCalls==3);
    partial.submit(a);
    ++clockMs;
    assert(record(partial,b,2).builds&&partial.d.imageCalls==3);
    partial.submit(b);
    clockMs+=1000;
    assert(record(partial,a,3).injects&&partial.d.imageCalls==4);
    partial.submit(a);
    assert(record(partial,b,4).reprojections);partial.submit(b);
    partial.resize(partial.fa);
    assert(partial.d.released==0);
    partial.resize(partial.fb);
    assert(!partial.d.released);
    assert(record(partial,a,5).reprojections);partial.submit(a);
    partial.resize(partial.fa);
    hostPruneHistoryBanks(&partial.d,0);
    assert(partial.d.released==3);
    partial.d.nextView=100;
    assert(!record(partial,a,6).reprojections);

    Scene sizes;
    // A one-pixel difference changes the grid despite identical half sizes.
    sizes.fa.world.key={640,480,a};sizes.fb.world.key={641,481,b};
    for(unsigned i=0;i<200;++i){
        const auto cb=(i&1)?a:b;
        auto r=record(sizes,cb,i+1);
        assert(!r.reprojections&&r.injects&&r.resolves);
        sizes.submit(cb);
    }
    const auto allocated=sizes.d.nextView-100;
    std::fprintf(stderr,"Froxel discard safe=%d, prefix recovery=%d, images for two sizes=%llu\n",
                 discarded,retry,(unsigned long long)allocated);
    sizes.resize(sizes.fa);sizes.resize(sizes.fb);
    assert(sizes.d.released==3&&sizes.d.host.historyBanks.size()==1);
    hostPruneHistoryBanks(&sizes.d,0);
    return discarded&&retry&&allocated==6&&sizes.d.released==6;
}
