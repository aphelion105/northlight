    // Memory guard (memory_guard.h): render-thread side. Called only at the frame
    // boundary, after endFrame() recycled every replay: no capture, draw or GPU
    // binding of the finished frame still refers to a cache entry. Every cache
    // here is optional and keyed by identity/version/contents, so a later lookup
    // misses and rebuilds from the live buffers. Shared immutable snapshots stay
    // valid for any holder; mesh-keyed caches use weak owners (no ABA reuse).
    struct MemoryTrim {size_t terrain=0,snapshots=0,indices=0,pool=0,gpu=0,snapshotDeferred=0,terrainDeferred=0;
        double quiesceMs=0,terrainMs=0,snapshotsMs=0,poolMs=0,replayGpuMs=0,meshPoolsMs=0,rigidMs=0;
        size_t total()const{return terrain+snapshots+indices+pool+gpu;}};
    bool memoryPressure=false;
    std::atomic<bool> workerMemoryTrim{false}; /* 0.3.153: the geometry builder thread drops its incremental local-geometry cache on its next request */
    std::atomic<bool> giMemoryTrim{false}; /* the GI worker frees its relight cache (ProbeRelightCache) on its next request */
    std::atomic<uint64_t> geometryMemoryDemand{0}; /* the geometry builder's refused aggregate floor while it stalls for memory (0: none); the guard's demand */
    bool staticRecoveryPaused=false,recoveryCacheLimits=false,memoryTerrainHalved=false;
    DWORD recoveryCacheSampleAt=0,replayUploadSampleAt=0,coldSourceSampleAt=0;
    bool coldSourcesRetained=false;
    uint64_t coldLargestFree=0; // Last complete asynchronous process walk.
    void updateReplayUploadHeadroom(){
        if(!gpuScene->meshPages.staticDefaultPages()||!memoryPressure)return;
        if(!worldMeshDrawable()){
            NorthlightReplayCopies::setPressureUploadHeadroom(false);
            replayUploadSampleAt=0;
            return;
        }
        const auto now=GetTickCount();
        if(replayUploadSampleAt&&DWORD(now-replayUploadSampleAt)<250)return;
        replayUploadSampleAt=now;
        MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;
        NorthlightReplayCopies::setPressureUploadHeadroom(GlobalMemoryStatusEx(&memory)&&
            NorthlightGeometryMemory::corrected(memory.ullAvailVirtual)>=320*NorthlightGeometryMemory::MiB);
    }
    bool worldMeshDrawable()const{return vertices&&indices&&active&&uploadedMap==active->map;}
    void reclaimInactiveCasters(bool expiredRegion=false){
        if(staticRecoveryPaused||!staticStream||worldMeshDrawable()||
           (!expiredRegion&&!geometryMemoryDemand.load(std::memory_order_relaxed)&&!meshRetry.waiting))return;
        // The last selected models are pinned indefinitely by lastNeeded and
        // the published snapshot even while no world can use them. Give the
        // geometry recovery priority, including a retained BVH whose DEFAULT
        // mesh was lost on Reset. Do this once, after all frame draws end.
        const auto cpu=staticScene?staticScene->stats.cpuBytes:0,metadata=staticScene?staticScene->stats.metadataBytes:0;
        staticRecoveryPaused=true;staticStream->setPaused(true);
        staticCasters.reset();staticMatcher.clear();staticM2Memory.clear();staticScene.reset();staticOwnerGeneration=UINT64_MAX;
        workerMemoryTrim.store(true,std::memory_order_relaxed);
        logf("STATIC SHADOW recovery paused=1 reason=%s scheduledCpuMiB=%.2f scheduledMetadataMiB=%.2f workerRelease=async",
             expiredRegion?"expired-region":"geometry-demand",double(cpu)/1048576,double(metadata)/1048576);
    }
    static constexpr size_t ReplayPoolBytes=48u*1024u*1024u;
    size_t replayPoolLimit()const{return recoveryCacheLimits?4u<<20:memoryPressure?ReplayPoolBytes/2:ReplayPoolBytes;}
    // Captures for screen effects continue during a region change. Bound their
    // reusable data until the incoming shadow mesh has finished staging.
    // Called after the draw consumers and their per-frame references are done.
    void updateRecoveryCacheLimits(){
        // Pressure can begin after the last skinned draw. An open worker still
        // needs the spare, and after a timeout it owns these caches until settled.
        if(memoryPressure&&prepareFrame!=PrepareFrame::Worker&&!prepareWorker.abandoned())
            prepareAbandonedCaches.reset();
        // A map transition or a rejected upload can precede the periodic
        // pressure signal. Still require a measured shortage below and
        // leave all per-page and contiguous allocation checks in place.
        // A retained region can still draw while the builder repeatedly
        // fails to fit its replacement. Start bounding spare CPU storage
        // on the first measured refusal instead of waiting for expiry.
        const bool blockedReplacement=geometryMemoryDemand.load(std::memory_order_relaxed)!=0;
        const bool waiting=sizeof(void*)==4&&retainSceneTargets&&
            (blockedReplacement||((memoryPressure||staticRecoveryPaused||meshRetry.waiting)&&!worldMeshDrawable()));
        bool on=waiting&&(blockedReplacement||recoveryCacheLimits);
        if(!waiting)recoveryCacheSampleAt=0;
        else if(!on){
            const auto now=GetTickCount();
            // The pressure episode outlives a low-VA sample. Keep warm
            // capture data when the incoming mesh has room to stage.
            if(!recoveryCacheSampleAt||DWORD(now-recoveryCacheSampleAt)>=250){
                recoveryCacheSampleAt=now;
                const NorthlightGeometryMemory::Budget recoveryBudget{512*NorthlightGeometryMemory::MiB,128*NorthlightGeometryMemory::MiB,true};
                const auto memory=geometryAdmission(recoveryBudget);
                on=memory.valid&&!NorthlightGeometryMemory::admits(memory,recoveryBudget);
            }
        }
        bool retain=false;
        if(on&&!blockedReplacement&&gpuScene->meshPages.staticDefaultPages()){
            const auto now=GetTickCount();
            retain=coldSourcesRetained;
            if(!coldSourceSampleAt||DWORD(now-coldSourceSampleAt)>=100){
                coldSourceSampleAt=now;
                MEMORYSTATUSEX m{};m.dwLength=sizeof m;
                retain=GlobalMemoryStatusEx(&m)&&NorthlightGeometryMemory::retainColdSources(
                    NorthlightGeometryMemory::corrected(m.ullAvailVirtual),coldLargestFree,retain);
            }
        }else coldSourceSampleAt=0;
        if(on!=recoveryCacheLimits||retain!=coldSourcesRetained){
            if(on&&!recoveryCacheLimits){freeReplays.clear();pooledSnapshotBytes=0;}
            recoveryCacheLimits=on;
            coldSourcesRetained=retain;
            replaySnapshots.setSharedSourceCeiling(on?(retain?24u:8u)<<20:std::numeric_limits<size_t>::max());
            replaySnapshots.setIndexCacheLimit(on?(retain?8u:4u)<<20:std::numeric_limits<size_t>::max());
            if(NorthlightDiagnostics::enabled())logf("WORLD recovery cache limits active=%u retained=%u builderBlocked=%u",unsigned(on),unsigned(retain),unsigned(blockedReplacement));
        }
        const uint64_t terrainLimit=uint64_t(on?4:memoryTerrainHalved?16:32)<<20;
        if(terrainBoundsCache.persistentByteLimit()!=terrainLimit)terrainBoundsCache.setPersistentByteLimit(terrainLimit);
    }
    void retireMapSources(){
        prepareQuiesce();
        auto& retirement=NorthlightStreaming::cpuRetirement();
        const auto terrain=terrainBoundsCache.clearPersistent(&retirement,nullptr);
        const auto replay=replaySnapshots.clearIndexCache(&retirement);
        if(NorthlightDiagnostics::enabled())logf("WORLD map sources retired terrainKiB=%zu replayKiB=%zu",terrain>>10,replay>>10);
    }
    MemoryTrim trimMemory(bool critical=true,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){
        MemoryTrim t;auto phaseStart=std::chrono::steady_clock::now();
        const auto elapsed=[&](){const auto now=std::chrono::steady_clock::now();const double ms=std::chrono::duration<double,std::milli>(now-phaseStart).count();phaseStart=now;return ms;};
        prepareQuiesce();stateBlocks.clear();t.quiesceMs=elapsed(); /* 0.3.177 */
        {const auto before=terrainBoundsCache.sourceLiveBytes()+terrainBoundsCache.sourceMetadataBytes();t.terrainDeferred=terrainBoundsCache.clearPersistent(critical&&!batch?nullptr:&NorthlightStreaming::cpuRetirement(),batch);const auto after=terrainBoundsCache.sourceLiveBytes()+terrainBoundsCache.sourceMetadataBytes();t.terrain=size_t(before-std::min(before,after));}
        t.terrainMs=elapsed();
        const auto sourceBefore=replaySnapshots.sourceLiveBytes()+replaySnapshots.sharedSourceMetadataBytes();
        {const auto before=replaySnapshots.indexCacheBytes();t.snapshotDeferred=replaySnapshots.clearIndexCache(critical&&!batch?nullptr:&NorthlightStreaming::cpuRetirement(),batch);t.indices=before-std::min(before,replaySnapshots.indexCacheBytes());} /* clears snapshots too */
        const auto sourceAfter=replaySnapshots.sourceLiveBytes()+replaySnapshots.sharedSourceMetadataBytes();t.snapshots=sourceBefore-std::min(sourceBefore,sourceAfter);
        t.snapshotsMs=elapsed();
        t.pool=pooledSnapshotBytes+freeReplays.size()*sizeof(Replay);freeReplays.clear();freeReplays.shrink_to_fit();pooledSnapshotBytes=0;
        t.poolMs=elapsed();
        t.gpu=replayGpuCache.bytes();replayGpuCache.clear();t.replayGpuMs=elapsed();
        t.gpu+=clearPointKeeps();
        // Keep resident alpha-test attachments for the next shadow update.
        // Recreating them here would need GPU growth while admission is blocked.
        t.gpu+=trimMeshPools();t.meshPoolsMs=elapsed(); /* 0.3.216: idle page buffers (never the active table), unless a staged upload is in progress */
        rigidMemoryClear(); /* 0.3.172: remembered rigid replays (their shared meshes and COM references) */
        t.rigidMs=elapsed();
        workerMemoryTrim.store(true,std::memory_order_relaxed);giMemoryTrim.store(true,std::memory_order_relaxed);
        return t;
    }
    // 0.3.172 near capture reserve (near_reserve.h): off under pressure and with ActorShadows=0.
    void setNearReserve(){replaySnapshots.setNearReserve(memoryPressure||!quality.actorShadows?0:NorthlightNearReserve::ReserveBytes);}
    // Demand keeps the existing world savings and one-shot trim, but terrain
    // retention is halved only after an actual low-address-space sample.
    void setMemoryPressure(bool on,bool halveTerrain){
        memoryPressure=on;memoryTerrainHalved=halveTerrain;if(on)clearPointKeeps();setNearReserve();
        replaySnapshots.setSnapshotCacheLimit(on?NorthlightDrawSnapshot::Frame::SnapshotCacheLimit/2:NorthlightDrawSnapshot::Frame::SnapshotCacheLimit);
        updateRecoveryCacheLimits();
        gpuScene->setMemoryPressure(on,halveTerrain);
    }
