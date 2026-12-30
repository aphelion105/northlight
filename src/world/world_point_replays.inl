// Per-frame replay ordering, palette instancing and exact range coalescing for local lights.
    using PointReplayRun=NorthlightReplayDrawState::Range;
    unsigned pointPaletteSpan(const Replay& p)const{
        const auto end=p.boundsWork.paletteSpan,first=p.boundsWork.paletteFirst;
        if(end<=first||end>75)return 0;
        const auto span=end-first;
        if(span>41||!p.pointBounds.valid||!p.indexed||p.type!=D3DPT_TRIANGLELIST||!p.count||!p.index||!p.stream[0]||
           p.projectionKind!=2||!(p.cutoff<0)||p.alphaMode||!p.program||!p.program->kernel.singleSkin())return 0;
        const auto& usage=p.constantUsage;
        if(usage.floats.first||usage.floats.count<31+3*end||usage.floats.count>256||usage.booleans.count||usage.integers.count)return 0;
        // The audited single-index position kernel reads c0 and three rows per
        // referenced bone. Keep projection overrides and overlapping literals
        // on the native path. Unrelated shader literals need no replay.
        bool controlDefined=false;
        for(const auto& def:p.program->definitions){
            if(!def.reg){if(controlDefined)return 0;controlDefined=true;}
            else if(def.reg>=256||(def.reg>=2&&def.reg<=5)||
                    (def.reg>=31+3*first&&def.reg<31+3*end))return 0;
        }
        const auto control=NorthlightActorDeformation::singleSkinControl(*p.program,p.constants);
        return control[0]==3&&control[1]==1?span:0;
    }
    bool pointSingleBonePacket(const Replay& p,size_t index,const PointLampSplits& lampSplits,
            NorthlightPointShadow::SingleBoneFace::Packet& out)const{
        // The order builder verified the typed single-influence layout,
        // c0 control, palette coverage and absence of literal overrides.
        if(index>=pointReplayPalette.size()||pointReplayPalette[index].span!=1||!p.shadowSkinned||!p.gpuCached||!p.shared||
           !p.shader||!(p.cutoff<=-1.f)||p.alphaMode)return false;
        const auto shader=captureShaders.find(p.originalShader);
        if(shader==captureShaders.end()||shader->second.replacement!=p.shader||
           !p.program||shader->second.program.get()!=p.program)return false;
        out.mesh=p.shared;out.geometry=p.shared.get();
        out.program=shader->second.program;out.shader=p.shader;
        out.draw={unsigned(p.base),p.min,p.vertices,p.start,p.count,p.offset[0],p.stride[0],
                  p.boundsWork.paletteFirst,unsigned(lampSplits.empty())};
        std::copy_n(p.constants+4*(31+3*p.boundsWork.paletteFirst),12,out.transform.begin());
        const auto split=lampSplits.find(index);
        if(split!=lampSplits.end()){
            if(split->second.empty()||split->second.size()>out.ranges.size())return false;
            for(const auto& part:split->second)out.ranges[out.rangeCount++]={part.first,part.second};
        }
        return true;
    }
    // Both packets have independently passed pointPaletteSpan. The palette draw
    // binds its own shader, declaration and instance stream. Only indexed
    // primitive addresses and the palette window survive from the native draw.
    static PointPaletteGeometry pointPaletteGeometry(const Replay& p){
        return {reinterpret_cast<uintptr_t>(p.index),p.start,p.count,p.base,
            reinterpret_cast<uintptr_t>(p.stream[0]),p.offset[0],p.stride[0],
            p.boundsWork.paletteFirst,p.boundsWork.paletteSpan};
    }
    // Plan once per capture, before any face walks the ordered packets. Pages
    // share immutable geometry, but each run has its own current pose.
    void planPointSkinPages(){
        pointSkinPages.clear();
        if(memoryPressure||!pointHasHeldLights||pointReplayOrder.size()<256)return;
        // Bound extra CPU storage to the number of GPU cache slots. Allocation
        // failure leaves all packets on their regular replay path.
        const auto limit=std::min(pointReplayOrder.size()/2,size_t(512));
        try{pointSkinPages.reserve(limit);}catch(const std::bad_alloc&){return;}
        for(size_t start=0;start+1<pointReplayOrder.size()&&pointSkinPages.size()<limit;){
            const auto index=pointReplayOrder[start];
            const auto& first=*replays[index];
            if(!weightedPageCompatible(first,first)||!weightedPageLayout(first.decl)){++start;continue;}
            auto& page=pointSkinPages.emplace_back();
            auto& plan=page.plan;
            page.triangles[0]=0;
            while(plan.count<plan.MaxParts&&start+plan.count<pointReplayOrder.size()){
                const auto next=pointReplayOrder[start+plan.count];
                const auto& p=*replays[next];
                if(!weightedPageCompatible(first,p)||!pointSkinCache.appendSkin(plan,p.shared,pointPrimitiveLimit,p.constantUsage.pageBones))break;
                page.packets[plan.count-1]=next;
                page.triangles[plan.count]=plan.triangles;
            }
            start+=std::max(1u,plan.count);
            if(plan.count<2){pointSkinPages.pop_back();continue;}
            for(unsigned i=0;i<plan.count;++i){
                auto& packet=pointReplayPalette[page.packets[i]];
                packet.skinPage=static_cast<unsigned short>(pointSkinPages.size());
                packet.skinPart=static_cast<unsigned short>(i);
            }
        }
    }
    // Depth-only opaque casters commute. Keep cutouts and unknown bounds as
    // barriers; group compatible geometry once for all lights and cube faces.
    void pointOrderReplays(){
        if(pointReplayOrderReady||shadowPalette.unsupported())return;
        const bool timed=NorthlightQuality::renderProfile(quality);const auto started=timed?QpcClock::now():0;
        pointReplayOrder.resize(replays.size());pointReplayPalette.resize(replays.size());
        pointReplaySortKeys.resize(replays.size());
#ifdef NORTHLIGHT_REPLAY_STAND
        std::unordered_map<const void*,uintptr_t> resourceOrder;
#endif
        const auto orderKey=[&](const void* resource){
#ifdef NORTHLIGHT_REPLAY_STAND
            // Opaque geometry can commute. Give each resource a rank in capture
            // order so a different heap layout cannot move groups next to barriers.
            if(resource&&NorthlightFrameParityClock::fixedProfileWork())
                return resourceOrder.try_emplace(resource,resourceOrder.size()+1).first->second;
#endif
            return reinterpret_cast<uintptr_t>(resource);
        };
        // Each range owns all order, palette and sort-key slots it reads
        // or writes. A retry initializes them again before sorting.
        const auto orderRange=[&](size_t begin,size_t limit){
            unsigned eligible=0;
            for(size_t i=begin;i<limit;++i){
                pointReplayOrder[i]=i;
                const auto& replay=*replays[i];
                const unsigned span=pointPaletteSpan(replay);
                pointReplayPalette[i]={i,span,span?pointPaletteGeometry(replay):PointPaletteGeometry{}};
#ifdef NORTHLIGHT_REPLAY_STAND
                if(span&&NorthlightFrameParityClock::fixedProfileWork()){
                    auto& geometry=pointReplayPalette[i].geometry;
                    std::get<0>(geometry)=orderKey(replay.index);
                    std::get<4>(geometry)=orderKey(replay.stream[0]);
                }
#endif
                eligible+=span!=0;
            }
            const auto opaque=[&](size_t i){const auto& p=*replays[i];return p.pointBounds.valid&&p.cutoff<=-1.f&&!p.alphaMode;};
            const auto replayKey=[&](size_t i)->PointReplaySortKey{const auto& p=*replays[i];
                // Bias D3D's signed 32-bit base vertex so unsigned key order
                // agrees with the signed order used by DrawIndexedPrimitive.
                return {orderKey(p.originalShader),orderKey(p.shader),orderKey(p.decl),orderKey(p.index),
                    orderKey(p.stream[0]),p.offset[0],p.stride[0],orderKey(p.stream[1]),p.offset[1],p.stride[1],
                    orderKey(p.stream[2]),p.offset[2],p.stride[2],orderKey(p.stream[3]),p.offset[3],p.stride[3],
                    static_cast<uintptr_t>(p.type),p.indexed,uint32_t(p.base)^0x80000000u,p.constantGroup,p.start,i};
            };
            const auto less=[&](size_t a,size_t b){
                const bool pa=pointReplayPalette[a].span!=0,pb=pointReplayPalette[b].span!=0;
                if(pa!=pb)return pa;
                if(!pa)return pointReplaySortKeys[a]<pointReplaySortKeys[b];
                const auto& ga=pointReplayPalette[a].geometry;
                const auto& gb=pointReplayPalette[b].geometry;
                return ga!=gb?ga<gb:a<b;
            };
            for(size_t first=begin;first<limit;){
                if(!opaque(first)){++first;continue;}
                size_t end=first+1;while(end<limit&&opaque(end))++end;
                if(end-first>1){
                    for(size_t i=first;i<end;++i)
                        if(!pointReplayPalette[i].span)pointReplaySortKeys[i]=replayKey(i);
                    std::sort(pointReplayOrder.begin()+first,pointReplayOrder.begin()+end,less);
                }
                first=end;
            }
            // Certify repeated geometry once after sorting. Each cube face then
            // compares packet identities without re-reading the bone rows.
            for(size_t n=begin+1;n<limit;++n){
                const size_t index=pointReplayOrder[n],previous=pointReplayOrder[n-1];
                auto& packet=pointReplayPalette[index];
                const auto& prior=pointReplayPalette[previous];
                if(!packet.span||packet.span!=prior.span||packet.geometry!=prior.geometry)continue;
                const auto& a=*replays[index];
                const auto& b=*replays[previous];
                const unsigned offset=4*(31+3*a.boundsWork.paletteFirst);
                if(a.constants==b.constants||!std::memcmp(a.constants+offset,b.constants+offset,packet.span*48))
                    packet.pose=prior.pose;
            }
            return eligible;
        };
        const size_t count=replays.size();
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        size_t cuts[NorthlightJobs::MaxWorkers+2]={};
        size_t pieces=1;
        if(count>=1024&&jobsOn()&&!memoryPressure){
            // A cut must stop both sorting and pose inheritance. A negative
            // fractional cutoff can stop the sort but still have a palette.
            const size_t lanes=std::min<size_t>(replayJobs_.workers()+1,count/256);
            for(size_t lane=1;lane<lanes;++lane){
                const size_t target=count/lanes*lane;
                for(size_t i=target;i<target+32;++i){
                    const auto& p=*replays[i];
                    if(!p.pointBounds.valid||p.alphaMode||!(p.cutoff<0)){
                        cuts[pieces++]=i+1;
                        break;
                    }
                }
            }
        }
        if(pieces>1){
            cuts[pieces]=count;
            unsigned eligible[NorthlightJobs::MaxWorkers+1];
            NorthlightJobs::parallelFloatRanges(replayJobs_,pieces,1,[&](size_t first,size_t end){
                for(size_t i=first;i<end;++i)eligible[i]=orderRange(cuts[i],cuts[i+1]);
            });
            for(size_t i=0;i<pieces;++i)pointCold.orderEligible+=eligible[i];
        }else
#endif
        {
            pointCold.orderEligible+=orderRange(0,count);
        }
        planPointSkinPages();
        pointCold.orderPackets+=unsigned(count);
        pointReplayCasters.invalidate();
        pointReplayOrderReady=true;if(timed)pointCold.order+=QpcClock::now()-started;
    }
    bool pointPaletteResources(){
        return shadowPalette.ensure(d,frames,[&](UINT bytes){return admitsGrowth("point-palette",bytes);},
            [&](const auto& create){return pointAllocate(pointCold.shaders,create);},
            [&](const auto& create){return pointAllocate(pointCold.shared,create);});
    }
    // Batch only adjacent compatible casters. Unsupported/alpha packets
    // stay barriers; unique geometry needs no sorting or frame-local allocations.
    HRESULT pointPaletteDraw(const std::vector<size_t>& candidates,size_t& at,const float* rows,bool& drawn){
        drawn=false;if(!shadowPalette.canAttempt(frames)||at+1>=candidates.size())return D3D_OK;
        const auto index=candidates[at];const auto& p=*replays[index];
        // The order builder certifies each immutable packet after replayBoundsJoin().
        const auto& packet=pointReplayPalette[index];
        const UINT span=packet.span;
        if(!span)return D3D_OK;
        size_t end=at+1;
        while(end<candidates.size()){
            const auto& next=pointReplayPalette[candidates[end]];
            if(next.span!=span||next.geometry!=packet.geometry)break;
            ++end;
        }
        if(end-at<2||!pointPaletteResources())return D3D_OK;
        drawn=true;
        return shadowPalette.submit(d,p,span,rows,at,end,
            [&](size_t n){return candidates[n];},[&](size_t n){return pointReplayPalette[n].pose;},
            [&](size_t n){return replays[n]->constants;},
            [&](unsigned packets,UINT count){
                ++pointDraws;++pointWork.replay;++pointWork.paletteDraws;pointWork.palettePackets+=packets;pointWork.paletteRegisters+=count*span*3;
                pointWork.paletteRebased+=p.boundsWork.paletteFirst?count:0;pointWork.paletteSavedRegisters+=count*p.boundsWork.paletteFirst*3;
                pointWork.duplicateInstances+=packets-count;pointWork.triangles+=uint64_t(p.count)*count;
                pointBatchesMerged+=packets-1;pointWork.replayMerged+=packets-1;
            });
    }
    HRESULT pointSkinDraw(const std::vector<size_t>& candidates,size_t& at,const float* rows,
                          NorthlightShadowReplay::Pass& pass){
        if(!pointReplayOrderReady||at+1>=candidates.size())return S_FALSE;
        const auto& packet=pointReplayPalette[candidates[at]];
        if(!packet.skinPage)return S_FALSE;
        auto& page=pointSkinPages[packet.skinPage-1];
        const auto& plan=page.plan;
        // A face can start in the middle of a page or omit any subset.
        // Only consecutive surviving packets have a continuous index range.
        const unsigned begin=packet.skinPart;
        unsigned end=begin+1;
        while(end<plan.count&&at+(end-begin)<candidates.size()&&
              candidates[at+(end-begin)]==page.packets[end])++end;
        unsigned count=end-begin;
        const bool gap=end+1<plan.count&&at+count<candidates.size()&&!memoryPressure&&
            pointReplayPalette[candidates[at+count]].skinPage==packet.skinPage;
        if(count<2&&!gap)return S_FALSE;
        auto& stats=pointSkinCache.stats;
        stats.planned+=count;stats.weighted+=count;
        auto& skin=page.skin;
        if(!pointSkinCache.prepareSkin(d,plan,skin,
            [&](unsigned n){return replays[page.packets[n]]->constants;},
            [&](unsigned bytes){return admitsGrowth("point shadow pages",bytes);}))return S_FALSE;
        // Check residency before spending any of the shared index upload budget.
        auto subset=gap?pointSkinSubset(page,candidates,at):ShadowIndexPair{};
        if(!subset.buffer&&count<2)return S_FALSE;
        // Only c2..c5 vary between projections of the same captured pose.
        std::memcpy(skin.registers+8,rows,16*sizeof(float));
        const auto& first=*replays[candidates[at]];
        const PointReplayRun run{3*page.triangles[begin],page.triangles[end]-page.triangles[begin],0,plan.vertices};
        HRESULT hr=pass.drawSkinPage(first.decl,first.shader,skin.vb,skin.ib,plan.stride(),
            skin.registers,31+plan.bones*3,run,&subset);
        if(FAILED(hr)){++stats.errors;return hr;}
        // A failed index override binds the original range instead. Consume
        // only what was drawn so the next run stays eligible for submission.
        if(subset.buffer){
            stats.planned+=subset.packets-count;stats.weighted+=subset.packets-count;
            count=subset.packets;
        }
        ++stats.pages;stats.batched+=count;stats.partial+=count!=plan.count;
        at+=count;++pointDraws;++pointWork.replay;
        pointWork.triangles+=subset.buffer?subset.run.count:run.count;
        pointBatchesMerged+=count-1;pointWork.replayMerged+=count-1;
        return D3D_OK;
    }
    static bool pointReplayBatchState(const Replay& first,const Replay& next,bool opaque){
        return next.type==first.type&&next.indexed==first.indexed&&
            next.decl==first.decl&&next.shader==first.shader&&next.originalShader==first.originalShader&&
            next.alphaMode==first.alphaMode&&!std::memcmp(&next.cutoff,&first.cutoff,sizeof(float))&&
            !std::memcmp(next.stream,first.stream,sizeof first.stream)&&
            !std::memcmp(next.offset,first.offset,sizeof first.offset)&&
            !std::memcmp(next.stride,first.stride,sizeof first.stride)&&
            ((opaque&&first.cutoff<=-1.f&&next.cutoff<=-1.f)||
             (next.texture==first.texture&&next.addressU==first.addressU&&next.addressV==first.addressV));
    }
    static bool pointReplayRangesJoin(const Replay& first,const Replay& next){
        const uint64_t end=uint64_t(first.start)+uint64_t(first.count)*3;
        return first.base==next.base&&first.index==next.index&&next.start>=first.start&&
            next.start<=end&&(next.start-first.start)%3==0;
    }
#include "world_shadow_index_pairs.inl"
    // The page VB still contains the omitted parts. Keep their vertex offsets
    // but copy only surviving triangles into the bounded replay index cache.
    ShadowIndexPair pointSkinSubset(const PointSkinPage& page,const std::vector<size_t>& candidates,size_t at){
        ShadowIndexPlan batch;
        const auto& plan=page.plan;
        unsigned base=0;
        for(unsigned i=0;i<plan.count&&at<candidates.size();++i){
            const auto* source=plan.parts[i].source;
            if(candidates[at]==page.packets[i]){
                // Leave longer runs intact instead of splitting them at the cap.
                if(batch.count==batch.parts.size())return {};
                batch.parts[batch.count++]={source,base};
                batch.run.count+=(*source)->primitiveCount;
                ++at;
            }
            base+=(*source)->vertexCount;
        }
        batch.run.vertices=plan.vertices;
        return loadShadowIndexBatch(batch);
    }
#ifdef NORTHLIGHT_REPLAY_STAND
    static bool pointIndexAdmissionReuse(){
        static const bool enabled=[] {
            const char* value=std::getenv("NORTHLIGHT_RETRACE_POINT_INDEX_ADMISSION_REUSE");
            return value&&value[0]=='1'&&value[1]=='\0';
        }();
        return enabled;
    }
#endif
    bool pointIndexRangeEligible(size_t index){
#ifdef NORTHLIGHT_REPLAY_STAND
        // pointOrderReplays runs after the bounds join and reseeds these
        // entries when the captured replay list changes for the next frame.
        auto& admission=pointReplayPalette[index].indexAdmission;
        if(pointIndexAdmissionReuse()&&admission!=PointIndexAdmission::Unknown){
            ++pointCold.indexAdmissionHits;
            return admission==PointIndexAdmission::Accepted;
        }
        ++pointCold.indexAdmissionTests;
        const bool eligible=shadowIndexPairEligible(*replays[index]);
        admission=eligible?PointIndexAdmission::Accepted:PointIndexAdmission::Rejected;
        return eligible;
#else
        return shadowIndexPairEligible(*replays[index]);
#endif
    }
    static bool pointIndexBatchesEnabled(){
#ifdef NORTHLIGHT_REPLAY_STAND
        static const bool enabled=[] {
            const char* value=std::getenv("NORTHLIGHT_RETRACE_POINT_INDEX_BATCHES");
            return !(value&&value[0]=='0'&&value[1]=='\0');
        }();
        return enabled;
#else
        return true;
#endif
    }
    ShadowIndexPair pointReplayIndexBatch(const std::vector<size_t>& candidates,size_t at,bool opaque){
        if(!pointReplayOrderReady||memoryPressure||candidates.size()-at<3)return {};
        const size_t firstIndex=candidates[at];
        const auto& first=*replays[firstIndex];
        if(pointReplayPalette[firstIndex].span||!pointIndexRangeEligible(firstIndex))return {};
        ShadowIndexPlan plan;
        if(!plan.append(first,pointPrimitiveLimit))return {};
        while(plan.count<plan.parts.size()&&at+plan.count<candidates.size()){
            const size_t index=candidates[at+plan.count];
            const auto& next=*replays[index];
            if(pointReplayPalette[index].span||next.constantGroup!=first.constantGroup||
               !pointIndexRangeEligible(index)||!pointReplayBatchState(first,next,opaque)||
               !plan.append(next,pointPrimitiveLimit))break;
        }
        if(!plan.gap||plan.count<3)return {};
        // Do not split a following contiguous run to fill the upload.
        if(at+plan.count<candidates.size()){
            const auto& next=*replays[candidates[at+plan.count]];
            if(pointReplayRangesJoin(*plan.last,next)&&pointReplayBatchState(*plan.last,next,opaque))return {};
        }
        return loadShadowIndexBatch(plan);
    }
    ShadowIndexPair pointReplayPair(const std::vector<size_t>& candidates,size_t at,bool opaque){
        if(!pointReplayOrderReady||memoryPressure||at+1>=candidates.size())return {};
        const size_t a=candidates[at],b=candidates[at+1];
        const auto& first=*replays[a];const auto& next=*replays[b];
        if(pointReplayPalette[a].span||pointReplayPalette[b].span||
           first.constantGroup!=next.constantGroup||!pointReplayBatchState(first,next,opaque))return {};
        if(!pointIndexRangeEligible(a)||!pointIndexRangeEligible(b))return {};
        const auto run=admittedShadowIndexPairRange(first,next);
        if(!run.count)return {};
        if(at+2<candidates.size()){
            const auto& after=*replays[candidates[at+2]];
            if(pointReplayRangesJoin(next,after)&&pointReplayBatchState(next,after,opaque))return {};
        }
        return loadShadowIndexPair(first,next,run);
    }
#ifdef NORTHLIGHT_REPLAY_STAND
    void auditPointReplayFace(const std::vector<size_t>& candidates,unsigned frame,unsigned face,bool skipOpaque)const{
        if(candidates.empty())return;
        unsigned opaque=0,cutout=0,unknown=0,single=0,weighted=0,singleRuns=0,bones=0;
        unsigned reindexPairs=0;
        size_t reindexWords=0;
        const Replay* previous=nullptr;
        for(size_t index:candidates){
            const auto& p=*replays[index];
            if(p.cutoff>-1.f||p.alphaMode){++cutout;bones=0;previous=nullptr;continue;}
            if(!p.pointBounds.valid){++unknown;bones=0;previous=nullptr;continue;}
            ++opaque;
            const unsigned span=pointPaletteSpan(p);
            if(span){
                ++single;
                if(!bones||bones+span>82){++singleRuns;bones=0;}
                bones+=span;
            }else{
                bones=0;
                using Kernel=NorthlightActorDeformation::Kernel;
                if(p.program&&p.indexed&&p.type==D3DPT_TRIANGLELIST&&p.projectionKind==2){
                    switch(p.program->kernel.evaluator){
                    case Kernel::Weighted: case Kernel::WeightedR0:
                    case Kernel::WeightedCommuted: case Kernel::WeightedR0Commuted: ++weighted;break;
                    default: break;
                    }
                }
            }
            if(previous&&previous->gpuCached&&p.gpuCached&&p.index&&p.indexed&&p.type==D3DPT_TRIANGLELIST&&
               p.count&&previous->count&&pointReplayBatchState(*previous,p,skipOpaque)&&
               previous->constantGroup==p.constantGroup){
                if(!pointReplayRangesJoin(*previous,p)){++reindexPairs;reindexWords+=size_t(p.count)*3;}
            }
            previous=&p;
        }
        logf("POINT_BATCH_AUDIT rendererFrame=%u slot=%u face=%u packets=%zu opaque=%u cutout=%u unknownBounds=%u single=%u singleRuns=%u weighted=%u reindexPairs=%u reindexTailWords=%zu",
            frame,pointIndex,face,candidates.size(),opaque,cutout,unknown,single,singleRuns,weighted,reindexPairs,reindexWords);
    }
#endif
    static bool pointEffectivePose(){
#ifdef NORTHLIGHT_REPLAY_STAND
        static const bool enabled=[] {
            const char* value=std::getenv("NORTHLIGHT_RETRACE_POINT_EFFECTIVE_POSE");
            return !(value&&value[0]=='0'&&value[1]=='\0');
        }();
        return enabled;
#else
        return true;
#endif
    }
    bool samePointRigidPose(const Replay& first,const Replay& next)const{
        if(!pointEffectivePose()||first.shadowSkinned||next.shadowSkinned||
           first.projectionKind!=2||next.projectionKind!=2||!first.gpuCached||!next.gpuCached||
           !(first.cutoff<=-1.f)||first.alphaMode||!first.shader)return false;
        // The caller has matched both shader handles. Re-registration can
        // replace the record while an older captured shader is still alive.
        const auto shader=captureShaders.find(first.originalShader);
        return shader!=captureShaders.end()&&shader->second.replacement==first.shader&&
            shader->second.pointRigidRows.sameBanks(first,next);
    }
    PointReplayRun pointReplayRun(const std::vector<size_t>& candidates,size_t& at,bool opaque){
        const auto& first=*replays[candidates[at++]];PointReplayRun run{first.start,first.count,first.min,first.vertices};
        if(!first.indexed||first.type!=D3DPT_TRIANGLELIST)return run;
        while(at<candidates.size()){
            const size_t index=candidates[at];const auto& next=*replays[index];
            // Identical triangles write identical depth. Their union is one
            // contiguous triangle list only on the same three-index boundary.
            const uint64_t end=uint64_t(run.start)+uint64_t(run.count)*3;
            if(next.start<run.start||next.start>end||(next.start-run.start)%3)break;
            if(next.base!=first.base||next.index!=first.index||!pointReplayBatchState(first,next,opaque))break;
            // Groups identify consecutive captures. Face culling and opaque
            // sorting can reunite equal poses from different capture groups.
            const bool crossGroup=next.constantGroup!=first.constantGroup;
            const bool differentBanks=crossGroup&&!NorthlightReplayPoses::sameCaptured(first,next);
            if(differentBanks&&(next.start!=end||!samePointRigidPose(first,next)))break;
            const UINT low=std::min(run.min,next.min);const uint64_t high=std::max(uint64_t(run.min)+run.vertices,uint64_t(next.min)+next.vertices);
            const uint64_t count=std::max<uint64_t>(run.count,uint64_t(next.start-run.start)/3+next.count);
            if(high>UINT_MAX||count>UINT_MAX||(pointPrimitiveLimit&&count>pointPrimitiveLimit))break;
#ifdef NORTHLIGHT_REPLAY_STAND
            pointCold.rigidPoseMerges+=differentBanks;
#endif
            pointWork.crossGroupMerged+=crossGroup;
            run.count=UINT(count);run.min=low;run.vertices=UINT(high-low);++at;++pointBatchesMerged;++pointWork.replayMerged;
        }
        return run;
    }

    static bool pointReplayStateReuse(){
#ifdef NORTHLIGHT_REPLAY_STAND
        static const bool reuse=[] {
            const char* value=std::getenv("NORTHLIGHT_RETRACE_POINT_REPLAY_STATE_REUSE");
            return !(value&&value[0]=='0'&&value[1]=='\0');
        }();
        return reuse;
#else
        return true;
#endif
    }
    template<class Check>
    bool submitPointReplayFace(NorthlightShadowReplay::Pass& replayPass,
                               const std::vector<size_t>& candidates,
                               const float* matrix,[[maybe_unused]] unsigned rendererFrame,[[maybe_unused]] unsigned face,
                               const Check& check,const PointLampSplits* lampSplits=nullptr){
        if(candidates.empty())return true;
        // Each face clears texture zero on exit and supplies its own projection.
        replayPass.beginFace(pointReplayStateReuse());
        ++pointCold.replayFaces;
        float rows[16];NorthlightWorldMath::replayProjection(context.inverseView,matrix,rows);
        // LocalShadowPS rebuilds perspective depth from patched TEXCOORD7.w;
        // the directional replay PS assumes orthographic w=1 and is invalid here.
#ifdef NORTHLIGHT_REPLAY_STAND
        if(pointShadowAuditEnabled()&&profileSampled())auditPointReplayFace(candidates,rendererFrame,face,replayPass.skipping());
#endif
        const char* failure="cube animated draw";
        const auto failed=[&](HRESULT hr,const char* operation){failure=operation;return hr;};
        const auto submit=[&](size_t& at)->HRESULT {
            const size_t index=candidates[at];
            const auto& p=replays[index];
            HRESULT hr=D3D_OK;
            ShadowIndexPair pair;
            if(!lampSplits){
                bool instanced=false;
                hr=pointPaletteDraw(candidates,at,rows,instanced);
                if(FAILED(hr))return failed(hr,"cube palette replay");
                if(instanced){replayPass.afterPalette();return D3D_OK;}
                hr=pointSkinDraw(candidates,at,rows,replayPass);
                if(hr!=S_FALSE)return FAILED(hr)?failed(hr,"cube skin page"):D3D_OK;
                if(pointIndexBatchesEnabled())pair=pointReplayIndexBatch(candidates,at,replayPass.skipping());
                if(!pair.buffer)pair=pointReplayPair(candidates,at,replayPass.skipping());
            }
            hr=replayPass.bindGeometry(*p,&pair);
            if(FAILED(hr))return failed(hr,"cube replay geometry state");
            const size_t first=at;
            PointReplayRun run{p->start,p->count,p->min,p->vertices};
            if(lampSplits)++at;
            else run=pair.buffer?pair.run:pointReplayRun(candidates,at,replayPass.skipping());
            const auto uploadFloats=NorthlightReplayPoses::weightedRunUploadRange(p->constantUsage,
                pair.buffer?pair.packets:at-first,[&](size_t i){return NorthlightReplayPoses::weightedPacketPaletteEnd(*replays[candidates[first+i]]);});
            if(!replayPass.preparePose(*p,rows,matrix,uploadFloats))return failed(E_FAIL,"cube replay pose");
            unsigned constantCalls=0,constantBytes=0;
            if(!replayPass.writeConstants(*p,NorthlightShadowReplay::PointConstants,
                [&](HRESULT result,const char* stage){
                    if(SUCCEEDED(result))return true;
                    hr=failed(result,stage);
                    return false;
                },[&](auto,size_t bytes){++constantCalls;constantBytes+=unsigned(bytes);}))return hr;
            pointCold.constantCalls+=constantCalls;
            pointCold.constantBytes+=constantBytes;
            pointCold.weightedConstantDraws+=uploadFloats.count!=0&&uploadFloats.count<p->constantUsage.floats.count;
            if(FAILED(hr=replayPass.bindMaterial(*p)))return failed(hr,"cube replay material state");
            const auto draw=[&](const PointReplayRun& range){
                const HRESULT result=replayPass.draw(*p,range);
                if(SUCCEEDED(result)){++pointDraws;++pointWork.replay;pointWork.triangles+=range.count;pointCold.fixedDraws+=NorthlightShadowAlpha::fixed(p->alphaMode);}
                return result;
            };
            if(lampSplits){
                const auto split=lampSplits->find(index);
                if(split!=lampSplits->end()){
                    const UINT stride=p->type==D3DPT_TRIANGLELIST?3:1;
                    for(const auto& part:split->second){
                        hr=draw({p->start+part.first*stride,part.second,p->min,p->vertices});
                        if(FAILED(hr))return failed(hr,"cube split emitter draw");
                    }
                    return D3D_OK;
                }
            }
            hr=draw(run);
            if(pair.buffer&&SUCCEEDED(hr)){
                at+=pair.packets;
                pointBatchesMerged+=pair.packets-1;
                pointWork.replayMerged+=pair.packets-1;
                if(pair.packets==2)++pointIndexedPairDraws;
                else {++pointIndexedBatchDraws;pointIndexedBatchPackets+=pair.packets;}
            }
            return hr;
        };
        const HRESULT replayResult=NorthlightShadowAlpha::drawSequence(d,candidates.size(),
            [&](size_t at){return replays[candidates[at]]->alphaMode;},
            [&](size_t at,auto draw){++pointCold.alphaScopes;return shadowReplayDraw(*replays[candidates[at]],draw);},
            submit);
        return check(replayResult,failure);
    }
