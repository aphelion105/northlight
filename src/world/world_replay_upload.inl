private:
    NorthlightReplayBulk::Layout replayBulkLayout;
    NorthlightReplayBulk::DrawList replayBulkDraws;
    NorthlightWorldReplayBuffers replayBuffers,replayOverflow[7];
    uint64_t replaySplitUploads=0,replayGrowthDenied=0,replayDroppedPackets=0;
    static bool replayAggregateFits(NorthlightGeometryMemory::Budget budget){
        MEMORYSTATUSEX m{};m.dwLength=sizeof m;
        return budget.valid&&GlobalMemoryStatusEx(&m)&&
               NorthlightGeometryMemory::corrected(m.ullAvailVirtual)>=budget.available;
    }
    bool compactReplayGrowth(uint64_t fullCapacity)const{
        // Growth can race ahead of the asynchronous memory-pressure sample.
        if(sizeof(void*)!=4||!boundedSceneEntry)return false;
        const auto budget=NorthlightGeometryMemory::dynamicBudget(fullCapacity);
        return (coldLargestFree&&coldLargestFree<budget.largest)||!replayAggregateFits(budget);
    }

    void provisionReplay(){
        if(sizeof(void*)!=4||!boundedSceneEntry||replayBuffers.vertexCapacity(0)||replayBuffers.indexCapacity())return;
        using namespace NorthlightGeometryMemory;
        auto budget=dynamicBudget(NorthlightWorldReplayBuffers::PrimaryVB+NorthlightWorldReplayBuffers::PrimaryIB);
        // Provision only with the full entry allowance, including room for
        // subsequent streaming and the driver's renamed slices.
        budget.available+=EntryHeadroom;
        // While the primary is empty this optional request repeats every frame.
        // Reject impossible totals before probing a fragmented 32-bit process.
        // A positive preflight still needs a fresh, contiguous region witness.
        if(!replayAggregateFits(budget)||!admits(probeGeometry(budget,nullptr,AdmissionSite::Growth),budget))return;
        if(replayBuffers.provision(d,fence())){
            replayGrowths+=2;
            if(NorthlightDiagnostics::enabled())logf("WORLD native replay provision vertexMiB=24 indexMiB=8");
        }
    }
    void expireGeometryScratch(){
        MEMORYSTATUSEX m{};m.dwLength=sizeof m;
        if(sizeof(void*)!=4||!boundedSceneEntry||!replayBuffers.provisioned()||
           geometryMemoryDemand.load(std::memory_order_relaxed)||!GlobalMemoryStatusEx(&m)||
           NorthlightGeometryMemory::corrected(m.ullAvailVirtual)<NorthlightGeometryMemory::ProcessReserve||
           (coldLargestFree&&coldLargestFree<NorthlightGeometryMemory::NativeColdContiguous)){
            releaseLiveTerrainBuffers();releaseReplayGPU();return;
        }
        // Preserve only reusable GPU storage. Region identity and cache
        // leases expire here. Device Reset still drops the storage too.
        liveTerrainGPU.expireRegion();liveTerrainIndices.clearBase();
        replayGpuCache.clear();detailBounds.clear();replayBulkDraws.clear();
        for(auto& page:replayOverflow)page.release(fence());
    }
public:
    void releaseReplayGPU(){
        replayGpuCache.clear();
        detailBounds.clear();
        replayBuffers.release(fence());
        for(auto& page:replayOverflow)page.release(fence());
        replayBulkDraws.clear();
    }
    // The command stream owns the device from here through the shadow passes.
    // CPU consumers always retain their own immutable mesh. A live VB/IB can
    // replace its GPU copy only when both captured ranges are still current.
    bool bindGameReplay(Replay& p){
        if(!p.shared||!p.indexed||p.type!=D3DPT_TRIANGLELIST||p.count!=p.shared->primitiveCount||
           p.vertices!=p.shared->vertexCount||p.stream[0]||p.index)return false;
        NorthlightCaptureMetadata::IndexedSource source;
        if(!replaySnapshots.indexedSource(*p.shared,p.decl,source)||
           !NorthlightTrackedBuffers::retainIndexedSource(source,p.stream[0],p.index))return false;
        for(unsigned s=1;s<4;++s)p.offset[s]=p.stride[s]=0;
        p.offset[0]=source.offset;p.stride[0]=source.stride;
        p.base=source.base;p.min=source.minimum;p.start=source.start;
        p.gpuCached=true;
        return true;
    }
    bool uploadReplay(bool allowCache=true){
        NorthlightCapturePhases::Scope<2> phase(captureSampled?&replayUploadPhases:nullptr);
        if(captureSampled)++replayUploadCalls;
        if(!allowCache){replayGpuCache.clear();for(auto& p:replays)if(p->gpuCached){for(auto& stream:p->stream)drop(stream);drop(p->index);p->min=0;}}
        {auto expire=streamingPhases.measure(NorthlightStreaming::PhaseProfile::ReplayExpire);replayGpuCache.beginFrame();}uint64_t cacheGrowthBytes=0;
        auto bindReplay=[&](Replay& p){
            auto growthAdmission=[&](size_t bytes){
                // Pending batches are not allocated yet. Reserve every admitted
                // mesh plus a stride of batch padding, including failed creates.
                uint64_t capacity=0;
                if(!NorthlightGeometryMemory::add(cacheGrowthBytes,bytes,capacity)||
                   !NorthlightGeometryMemory::add(capacity,p.mesh().streams[0].stride,capacity)||
                   !admitsGrowth("replay-cache",capacity))return false;
                cacheGrowthBytes=capacity;return true;
            };
            NorthlightReplayGPU::bindResident(replayGpuCache,d,p,allowCache,growthAdmission);
        };
        replayTimeDeferredIndices.clear();
        bool needsBulk=false;
        const auto* mirror=constantEpochSource.mirror;
        const bool gameSources=sizeof(void*)==4&&boundedSceneEntry&&allowCache&&
            NorthlightReplayCopies::enabled.load(std::memory_order_relaxed)&&
            // Effects run inside RawScope. Only the serialized owner and the
            // tracked resource generations are needed, never cached bindings.
            mirror&&mirror->heldByThisThread()&&mirror->enabled&&!mirror->recording&&
            mirror->gate.exclusive.load(std::memory_order_relaxed);
        unsigned gameBound=0;size_t gameBytes=0;
        {auto bind=streamingPhases.measure(NorthlightStreaming::PhaseProfile::ReplayBind);
        for(size_t i=0;i<replays.size();++i){
            if(gameSources&&bindGameReplay(*replays[i])){
                if(captureSampled){++gameBound;gameBytes+=replays[i]->mesh().byteSize();}
                continue;
            }
            bindReplay(*replays[i]);
            if(!replays[i]->gpuCached){needsBulk=true;if(replayGpuCache.timeDeferredLast())replayTimeDeferredIndices.push_back(i);}}
        NorthlightReplayGPU::commitAdmissions(replayGpuCache,replays,bindReplay);}
        phase.next(1); // Layout, bulk-buffer growth/copy and output bindings.
        UINT totals[4]={};std::uint64_t totalIndices=0;size_t sharedBulkDraws=0,sharedBulkBytes=0,multiStreamDraws=0,layoutScanned=0;
        replayBulkDraws.clear();
        /* 0.3.211 (task 31): a single-stream bulk replay sits at a stride multiple (rel) so every one binds the ring slot start
           and selects its vertices by BaseVertexIndex/start: same-stride replays share one SetStreamSource. Layout and the
           address-space prefix fit both go through bulkPlace, so they stay byte-identical. Multi-stream: 16-padded, as before. */
        auto singleStream=[](const auto& p){const auto& m=p.mesh();return !m.streams[0].bytes.empty()&&m.streams[0].stride&&m.streams[1].bytes.empty()&&m.streams[2].bytes.empty()&&m.streams[3].bytes.empty();};
        auto bulkPlace=[&](const auto& p,bool single,unsigned s,std::uint64_t total,std::uint64_t& at){ /* single: singleStream(p), computed once per replay */
            const auto& source=p.mesh().streams[s];
            if(s==0&&single){at=(total+source.stride-1)/source.stride*source.stride;return at+source.bytes.size();}
            at=(total+15)&~std::uint64_t(15);return at+((source.bytes.size()+15)&~std::size_t(15));};
        // Full layout always runs first, preserving the original per-frame limits.
        // On native x86 under pressure, only the last page may need growth.
        struct Page {size_t first;UINT vertices[4],indices;};
        Page pages[1+sizeof(replayOverflow)/sizeof(replayOverflow[0])]={};
        size_t last=0;
        auto buffers=[&](size_t page)->NorthlightWorldReplayBuffers&{return page?replayOverflow[page-1]:replayBuffers;};
        auto layout=[&](size_t count){
            size_t page=0;
            for(auto& t:totals)t=0;totalIndices=0;sharedBulkDraws=sharedBulkBytes=multiStreamDraws=0;replayBulkLayout.begin();replayBulkDraws.clear();
            layoutScanned+=count;
            for(size_t i=0;i<count;++i){
                if(page<last&&i==pages[page+1].first){
                    for(unsigned s=0;s<4;++s){pages[page].vertices[s]=totals[s];totals[s]=0;}
                    pages[page].indices=UINT(totalIndices*4);totalIndices=0;++page;
                }
                auto& p=replays[i];if(p->gpuCached)continue;
                replayBulkDraws.add(i);
                const size_t owner=replayBulkLayout.add(p->shared.get(),i);
                if(owner!=i){const auto& first=*replays[owner];
                    for(unsigned s=0;s<4;++s){p->stride[s]=first.stride[s];p->offset[s]=first.offset[s];}
                    p->start=first.start;p->base=first.base;p->bulkSingle=first.bulkSingle;++sharedBulkDraws;sharedBulkBytes+=p->mesh().byteSize();continue;
                }
                const bool single=p->bulkSingle=singleStream(*p);
                for(unsigned s=0;s<4;++s){auto& source=p->mesh().streams[s];p->stride[s]=source.stride;
                    std::uint64_t at=0;const std::uint64_t next=bulkPlace(*p,single,s,totals[s],at);
                    if(next>64u*1024u*1024u){layoutScanned-=count-i-1;return false;}
                    p->offset[s]=UINT(at);totals[s]=UINT(next);}
                p->start=p->indexed?UINT(totalIndices):0;p->base=0;totalIndices+=p->mesh().indices.size();
                if(single){const UINT first=p->offset[0]/p->stride[0];if(p->indexed)p->base=INT(first);else p->start=first;} // offset[0] is still relative here
                else multiStreamDraws+=!p->mesh().streams[1].bytes.empty()||!p->mesh().streams[2].bytes.empty()||!p->mesh().streams[3].bytes.empty();}
            return totalIndices<=16u*1024u*1024u;
        };
        // A creation-time deferral must never force bulk growth (or exceed the
        // bulk limits): then create those meshes exactly as 0.3.137 would.
        if(needsBulk){provisionReplay();const bool fits=layout(replays.size());bool grow=!fits||totalIndices*4>replayBuffers.indexCapacity();
         for(unsigned s=0;s<4;++s)grow=grow||totals[s]>replayBuffers.vertexCapacity(s);
         if(grow&&!replayTimeDeferredIndices.empty()){
             replayGpuCache.ignoreTimeBudget(true);
             for(size_t i:replayTimeDeferredIndices){bindReplay(*replays[i]);replayBudgetOverrides+=replays[i]->gpuCached;}
             replayGpuCache.ignoreTimeBudget(false);
         }
         if(!fits||(grow&&!replayTimeDeferredIndices.empty())){if(!layout(replays.size()))return false;}}
        {const auto& cache=replayGpuCache.stats();streamingPhases.record(NorthlightStreaming::PhaseProfile::ReplayCreate,cache.createMs);
         replayCreatedPeak=std::max(replayCreatedPeak,cache.created);replayTimeDeferred+=cache.timeDeferred;}
        auto prefixFit=[&](const NorthlightWorldReplayBuffers& ring,size_t first){
            UINT running[4]={};std::uint64_t runningIndices=0;
            for(size_t i=first;i<replays.size();++i){
                const auto& p=*replays[i];
                if(p.gpuCached||!replayBulkLayout.unique(i))continue;
                const bool single=singleStream(p);
                for(unsigned s=0;s<4;++s){
                    std::uint64_t at=0;
                    const auto next=bulkPlace(p,single,s,running[s],at);
                    if(next>ring.vertexCapacity(s))return i;
                    running[s]=UINT(next);
                }
                runningIndices+=p.mesh().indices.size();
                if(runningIndices*4>ring.indexCapacity())return i;
            }
            return replays.size();
        };
        bool compact=false;
        {auto growth=replayBuffers.growthFor(totals,UINT(totalIndices*4));
         if(growth.needed&&compactReplayGrowth(growth.capacity)){
             compact=true;
             // Keep every reusable prefix. Small overflow pages can grow in
             // place of adding another page for every stride of new geometry.
             while(last+1<std::size(pages)){
                 const auto& ring=buffers(last);
                 const auto fit=prefixFit(ring,pages[last].first);
                 if(fit==replays.size()||fit==pages[last].first)break;
                 const auto& next=buffers(last+1);
                 if(last&&ring.vertexCapacity(0)<(2u<<20)&&ring.indexCapacity()<(2u<<20)&&
                    !next.vertexCapacity(0)&&!next.indexCapacity())break;
                 pages[++last].first=fit;
             }
             if(last&&!layout(replays.size()))return false;
             growth=buffers(last).growthFor(totals,UINT(totalIndices*4),true);
         }
         if(growth.needed&&!admitsGrowth("replay-growth",growth.capacity)){
             ++replayGrowthDenied;
             // Optional residency must not displace casters that the original
             // bulk path could fit. Reclaim it before applying the old fallback.
             if(allowCache&&replayGpuCache.bytes()){
                 if(captureSampled)++replayUploadFallbacks;
                 ++replayFallbacks;
                 phase.stop(); // The recursive retry owns its own interval.
                 return uploadReplay(false);
             }
             size_t fit=prefixFit(buffers(last),pages[last].first);
             if(last&&fit==pages[last].first)--last;
             // The bounds job borrows packet constants. Apply its results to
             // the original packet order before moving or discarding anything.
             replayBoundsJoin();
             // A bulk miss doesn't invalidate later live game bindings or
             // duplicates of an uploaded prefix mesh. Keep those draws in
             // order, with no new bytes or changes to prefix page boundaries.
             // Test against the original prefix, never a moved suffix index.
             const size_t prefix=fit;
             if(compact||gameSources)for(size_t i=prefix;i<replays.size();++i){
                 if(!replays[i]->gpuCached&&replayBulkLayout.owner(i)>=prefix)continue;
                 replays[fit++].swap(replays[i]);
             }
             replayDroppedPackets+=replays.size()-fit;
             if(prepareUnsettled())for(size_t i=fit;i<replays.size();++i)recycleReplay(replays[i].release()); /* 0.3.177: quarantined */
             replays.resize(fit);if(!layout(fit))return false;
         }}
        const UINT indexBytes=UINT(totalIndices*4);
        const auto checked=[&](HRESULT result,const char* action){return check(result,action);};
        if(last){
            pages[last].indices=indexBytes;
            for(unsigned s=0;s<4;++s)pages[last].vertices[s]=totals[s];
            for(size_t i=0;i<=last;++i){
                const auto& page=pages[i];
                const auto end=i==last?replays.size():pages[i+1].first;
                const NorthlightReplayBulk::Partition draws{replayBulkDraws,replayBulkLayout,page.first,end};
                if(!buffers(i).upload(d,fence(),streamingPhases,replayGrowths,page.vertices,page.indices,replayBulkLayout,draws,replays,checked,true))return false;
            }
            ++replaySplitUploads;
        }else if(!replayBuffers.upload(d,fence(),streamingPhases,replayGrowths,totals,indexBytes,replayBulkLayout,replayBulkDraws,replays,checked,compact))return false;
        phase.stop(); // Report I/O is not part of cache/bulk timing.
        if(captureSampled){size_t bulk=indexBytes;for(auto total:totals)bulk+=total;
            for(size_t i=0;i<last;++i){bulk+=pages[i].indices;for(auto total:pages[i].vertices)bulk+=total;}
            const auto residency=NorthlightReplayGPU::batchStats(replayGpuCache);
            if(gameSources)deferLogf("MODEL game buffers packets=%u bytes=%zu total=%zu",gameBound,gameBytes,replays.size());
            deferLogf("GPU_SCENE consumer=shadows worldFrame=%u residentHits=%u crossConsumerHits=%u reusedDrawBytes=%zu ownedBytes=%zu ownedLimitMiB=%zu spareLoans=%u spareLoanedBytes=%zu sceneChargedBytes=%zu sceneLimitBytes=%zu",frames,replayGpuCache.counters().hits,replayGpuCache.counters().crossOwner,replayGpuCache.reused(),replayGpuCache.bytes(),replayGpuCache.limit()>>20,replayGpuCache.counters().loans,replayGpuCache.counters().loanedBytes,gpuScene->native.chargedBytes(),std::min(gpuScene->native.totalLimit(),gpuScene->materials.limit()+gpuScene->shadows.limit()));
            deferLogf("MODEL GPU cache hits=%u reusedBytes=%zu newBytes=%zu residentBytes=%zu bulkUploadBytes=%zu batches=%zu batchBytes=%zu liveBytes=%zu separateBytes=%zu batchedUploads=%u separateUploads=%u compactions=%u compactedBytes=%zu batchFailures=%u",replayGpuCache.hits(),replayGpuCache.reused(),replayGpuCache.uploaded(),replayGpuCache.bytes(),bulk,
                residency.batches,residency.batchBytes,residency.liveBytes,residency.separateBytes,residency.batchedUploads,residency.separateUploads,residency.compactions,residency.compactedBytes,residency.batchFailures);
            deferLogf("MODEL bulk sharing duplicateDraws=%zu avoidedBytes=%zu actualBytes=%zu multiStreamDraws=%zu packets=%zu bulkPackets=%zu layoutScanned=%zu indexedTraversal=%u",sharedBulkDraws,sharedBulkBytes,bulk,multiStreamDraws,replays.size(),replayBulkDraws.size(),layoutScanned,unsigned(replayBulkDraws.indexed()));
            const auto population=replayGpuCache.population();const auto& policy=replayGpuCache.stats();
            deferLogf("MODEL GPU policy entries=%zu resident=%zu probation=%zu countPressure=%u bytePressure=%u roomRejected=%u promotionCountOnly=%u promotionCountRejected=%u evictions=%u warmup=%u uploadDeferred=%u admissionRejected=%u entryLimit=%zu scanPasses=%u scanVisits=%u scanMemoHits=%u attemptDeferred=%u uploadByteDeferred=%u expiredEntries=%u expiredBytes=%zu evictionChecks=%u lruMoves=%u",population.entries,population.resident,population.probation,policy.countPressure,policy.bytePressure,policy.roomRejected,policy.promotionCountOnly,policy.promotionCountRejected,policy.evictions,policy.warmup,policy.uploadDeferred,policy.admissionRejected,replayGpuCache.entryLimit(),policy.scanPasses,policy.scanVisits,policy.scanMemoHits,policy.attemptDeferred,policy.uploadByteDeferred,policy.expiredEntries,policy.expiredBytes,policy.evictionChecks,policy.lruMoves);
            const auto& cleared=replayGpuCache.clearStats();
            deferLogf("MODEL GPU clears lifetimeCalls=%llu lifetimeEntries=%llu lifetimeBytes=%llu",(unsigned long long)cleared.calls,(unsigned long long)cleared.entries,(unsigned long long)cleared.bytes);
            const auto& captureWork=shadowPrograms.captureWork();
            deferLogf("SHADOW shader policy lifetimeCandidates=%llu compactCreated=%llu fullFallback=%llu fullWords=%llu compactWords=%llu",(unsigned long long)captureWork.candidates,(unsigned long long)captureWork.compactCreated,(unsigned long long)captureWork.fullFallback,(unsigned long long)captureWork.fullWords,(unsigned long long)captureWork.compactWords);
        }
        return true;
    }
