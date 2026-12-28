    using PointReplayRuns=std::vector<std::pair<UINT,UINT>>;
    using PointLampSplits=std::map<size_t,PointReplayRuns>;
    struct PointLampReplay {
        Batch placed;
        const NorthlightEquipmentLights::Tracker::Entry* native=nullptr;
        std::unique_ptr<NorthlightNativeFixtureShadow::ShellIndex> nativeIndex;
    };
    NorthlightWmoLampShadow::SourceIndex pointLampSources;
    struct PlacedLampMemo {
        std::uint64_t generation=0;
        std::vector<size_t> parts;
        Batch shell;
    };
    std::array<PlacedLampMemo,8> placedLampMemo;
    unsigned placedLampNext=0;
    struct PlacedShellMemo {
        std::weak_ptr<const NorthlightDrawSnapshot::Mesh> mesh;
        std::weak_ptr<const Batch::LampTriangles> shell;
        std::weak_ptr<const NorthlightActorDeformation::Program> program;
        std::array<D3DVERTEXELEMENT9,MAXD3DDECLLENGTH+1> declaration;
        unsigned firstRow=0;
        std::vector<float> constants;
        D3DPRIMITIVETYPE topology{};
        UINT declarationCount=0;
        bool matched=false,attached=false;
        PointReplayRuns runs;
    };
    // A single room can have 128 live lamp/mesh pairs. Leave room for
    // changing poses so a single new pair cannot evict each next lookup.
    static constexpr unsigned PlacedShellCapacity=160;
    std::array<PlacedShellMemo,PlacedShellCapacity> placedShellMemo;
    NorthlightPointShadow::RecentSlots<PlacedShellCapacity> placedShellSlots;
    std::array<float,16> placedShellView{};
    struct PointWorldTriangles {
        struct Entry {
            Batch::LampTriangles triangles;
            NorthlightGI::Vec3 low{},high{};
            bool built=false,valid=false;
        };
        // Replay indices only identify the same frozen inputs within this pass.
        struct Key {
            std::shared_ptr<const NorthlightActorDeformation::Program> program;
            std::uintptr_t tag;
            bool cache,attached;
        };
        // Gather only actual misses. The declaration cache may evict an
        // earlier layout during classification, so copy its active elements.
        struct Build {
            size_t index;
            const Replay* replay;
            Key key;
            UINT count;
            D3DVERTEXELEMENT9 layout[MAXD3DDECLLENGTH+1];
        };
        static constexpr size_t MaxBatch=64;
        std::vector<Build> builds;
        bool parallel=false;
        std::vector<Entry> entries;
        std::vector<NorthlightActorDeformation::Position> positions;
        size_t trianglesLeft=16*1024*1024/sizeof(Batch::LampTriangles::value_type);
        bool prepared=false;
        void prepare(size_t count)noexcept{
            if(prepared)return;
            prepared=true;
            try{entries.resize(std::min(count,size_t(4096)));}catch(const std::bad_alloc&){}
        }
    };
    void clearPlacedLampMemos(){
        for(auto& memo:placedLampMemo)memo=PlacedLampMemo{};
        for(auto& memo:placedShellMemo)memo=PlacedShellMemo{};
        placedLampNext=0;placedShellSlots.clear();
    }
    struct NativeShellMemo {
        std::array<float,1024> constants{};std::array<float,16> inverse{};
        std::array<float,3> point{};
        NorthlightNativeFixtureShadow::Prepared prepared;
        NorthlightDrawSnapshot::Mesh ownedMesh;
        Batch::LampTriangles local,worldTriangles;
        std::vector<NorthlightActorDeformation::Position> world;
        bool matched=false;PointReplayRuns runs;
    };
    using NativeShellCache=NorthlightNativeFixtureShadow::Cache<NorthlightDrawSnapshot::Mesh,
        NorthlightNativeFixtures::Catalog,NorthlightActorDeformation::Program,NativeShellMemo>;
    NativeShellCache nativeShells;
    using PointPositions=std::vector<NorthlightActorDeformation::Position>;
    static bool pointLocalPositions(const Replay& p,const D3DVERTEXELEMENT9* elements,UINT elementCount,PointPositions& raw){
        const D3DVERTEXELEMENT9* position=nullptr;
        for(UINT i=0;i<elementCount&&elements[i].Stream!=0xff;++i)if(elements[i].Usage==D3DDECLUSAGE_POSITION&&!elements[i].UsageIndex){if(position)return false;position=elements+i;}
        if(!position||position->Stream>=4||position->Method!=D3DDECLMETHOD_DEFAULT)return false;
        const auto& stream=p.mesh().streams[position->Stream];const unsigned width=NorthlightDrawSnapshot::declarationBytes(position->Type);
        if(!width||unsigned(position->Offset)+width>stream.stride||!p.mesh().vertexCount||std::uint64_t(p.mesh().vertexCount-1)*stream.stride+position->Offset+width>stream.bytes.size())return false;
        raw.resize(p.mesh().vertexCount);
        for(UINT i=0;i<p.mesh().vertexCount;++i){NorthlightActorDeformation::Four value;
            if(!NorthlightActorDeformation::decodeElement(stream.bytes.data()+std::size_t(i)*stream.stride+position->Offset,position->Type,value))return false;
            raw[i]={value[0],value[1],value[2]};}
        return true;
    }
    static bool pointBindPositions(const Replay& p,const D3DVERTEXELEMENT9* elements,UINT count,PointPositions& positions,
                                   const NorthlightLightAttachments::Attachment& owner){
        if(!pointLocalPositions(p,elements,count,positions))return false;
        const auto& m=owner.placement;
        for(auto& v:positions){
            const auto axis=[&](unsigned k){return m[3*k]*v.x+m[3*k+1]*v.y+m[3*k+2]*v.z+m[9+k];};
            v={axis(0),axis(1),axis(2)};
        }
        return true;
    }
    bool pointOwnNativeShell(const Replay& p,const NorthlightLocalLights::Light& light,PointReplayRuns& remaining,PointLampReplay& lamp){
        const auto* entry=lamp.native;
        if(!entry||!nativeFixtures||!entry->fixtureTag||entry->fixtureTag>nativeFixtures->records.size()||(p.cutoff>=0&&p.cutoff!=.5f)||p.count<4||p.count>4096||
           p.mesh().vertexCount>12288||p.count!=p.mesh().primitiveCount||(p.type!=D3DPT_TRIANGLELIST&&p.type!=D3DPT_TRIANGLESTRIP))return false;
        if(!p.pointBounds.valid||!nativeFixtures->records[entry->fixtureTag-1].shellCount)return false;
        for(unsigned k=0;k<3;++k)
            if(std::fabs(light.position[k]-(entry->source.position[k]+entry->emitterOffset[k]))>.0025f)return false;
        for(unsigned k=0;k<3;++k)if(entry->source.position[k]<p.pointBounds.low[k]-.003f||entry->source.position[k]>p.pointBounds.high[k]+.003f)return false;
        ++pointCold.nativeShellChecks;
        CpuScope work(NorthlightQuality::renderProfile(quality)?&pointCold.nativeShell:nullptr);
        const auto program=actorPrograms.find(p.originalShader);const D3DVERTEXELEMENT9* elements=nullptr;UINT elementCount=0;
        if(program==actorPrograms.end()||!program->second||!declarationCache.get(p.decl,elements,elementCount))return false;
        const auto declaration=NorthlightNativeFixtures::hash(elements,elementCount*sizeof(*elements));
        const auto source=unsigned((entry->nativeId-1)&63);
        const NativeShellCache::Input input{p.shared,nativeFixtures,program->second,declaration,entry->fixtureTag,source,p.type==D3DPT_TRIANGLESTRIP};
        const auto cached=nativeShells.find(input);
        if(cached.rejected){++pointCold.nativeRejectedHits;return false;}
        auto* memo=cached.data;
        NativeShellMemo transient;
        if(memo){
            if(!std::memcmp(memo->constants.data(),p.constants,sizeof memo->constants)&&!std::memcmp(memo->inverse.data(),context.inverseView,sizeof memo->inverse)&&!std::memcmp(memo->point.data(),entry->source.position,sizeof memo->point)){
                remaining=memo->runs;return memo->matched;}}
        else{
            memo=&transient;
            const auto reject=[&](){nativeShells.reject(input);return false;};
            const auto& record=nativeFixtures->records[entry->fixtureTag-1];
            const NorthlightNativeFixtures::ShellView shell{nativeFixtures->shells.data()+record.shellFirst,record.shellCount};
            if(!lamp.nativeIndex)lamp.nativeIndex=std::make_unique<NorthlightNativeFixtureShadow::ShellIndex>(NorthlightNativeFixtureShadow::indexShells(shell,source));
            std::vector<NorthlightActorDeformation::Position> raw;
            if(!pointLocalPositions(p,elements,elementCount,raw))return false;
            if(!lamp.nativeIndex->possible(raw))return reject();
            if(!StaticShadowDedup::makeTriangles(raw,p.mesh().indices,p.mesh().indexed,p.count,input.strip,memo->local,4096))return false;
            memo->prepared=NorthlightNativeFixtureShadow::prepare(shell,*lamp.nativeIndex,memo->local);if(!memo->prepared.valid())return reject();
            NorthlightPointShadow::casterRuns(memo->prepared.excluded,memo->runs);
            NorthlightActorDeformation::Binding bindings[16];std::size_t bindingCount=0;unsigned provided=0,streams=0;
            if(!NorthlightActorDeformation::transientBindings(*program->second,p.mesh(),elements,elementCount,bindings,bindingCount,provided))return false;
            for(std::size_t i=0;i<bindingCount;++i)streams|=1u<<bindings[i].element.Stream;
            if(!NorthlightNativeFixtureShadow::compact(p.mesh(),input.strip,streams,memo->prepared,memo->local,memo->ownedMesh))return false;
            memo=nativeShells.publish(input,transient);
        }
        // Membership survives camera/pose changes. Only the current rigid fit,
        // source anchor and all owned vertices are checked again, in linear work.
        if(!NorthlightActorDeformation::worldPositions(*program->second,memo->ownedMesh,elements,elementCount,p.constants,context.inverseView,memo->world)||
           !StaticShadowDedup::makeTriangles(memo->world,memo->ownedMesh.indices,true,memo->ownedMesh.primitiveCount,false,memo->worldTriangles,4096))return false;
        const bool matched=NorthlightNativeFixtureShadow::verify(memo->prepared,memo->local,memo->worldTriangles,entry->source.position);memo->matched=matched;
        remaining.clear();if(matched)remaining=memo->runs;
        std::copy_n(p.constants,1024,memo->constants.begin());std::copy_n(context.inverseView,16,memo->inverse.begin());std::copy_n(entry->source.position,3,memo->point.begin());
        return matched;
    }
    static bool outsideShell(const PointWorldTriangles::Entry& geometry,const Batch& shell){
        constexpr float pad=NorthlightWmoLampShadow::MaxRoundTripTolerance;
        const auto& lo=geometry.low;const auto& hi=geometry.high;
        const auto& shellLo=shell.boundsLow;const auto& shellHi=shell.boundsHigh;
        // Reject only if the exact CPU positions cannot match the shell.
        // Keep the same pad as the conservative replay bounds above.
        return hi.x<shellLo.x-pad||lo.x>shellHi.x+pad||
            hi.y<shellLo.y-pad||lo.y>shellHi.y+pad||
            hi.z<shellLo.z-pad||lo.z>shellHi.z+pad;
    }
    static void pointBuildWorld(PointWorldTriangles::Entry& out,const Replay& p,
            const NorthlightActorDeformation::Program& program,const D3DVERTEXELEMENT9* elements,UINT count,
            const float* inverse,PointPositions& positions,bool attached){
        out.valid=(attached?pointBindPositions(p,elements,count,positions,*p.attachment):
            NorthlightActorDeformation::worldPositions(program,p.mesh(),elements,count,p.constants,inverse,positions))&&
            StaticM2Dedup::boundsOf(positions,out.low,out.high)&&
            StaticShadowDedup::makeTriangles(positions,p.mesh().indices,p.mesh().indexed,p.count,p.type==D3DPT_TRIANGLESTRIP,out.triangles,4096);
        out.built=true;
    }
    bool pointOwnShell(const Replay& p,const Batch& shell,PointReplayRuns& remaining,PointWorldTriangles* world=nullptr,size_t index=0){
        if(!shell.lampTriangles||shell.count!=shell.lampTriangles->size()||(p.cutoff>=0&&p.cutoff!=.5f)||!p.count||p.count>4096||
           p.mesh().vertexCount>12288||p.count!=p.mesh().primitiveCount||(p.type!=D3DPT_TRIANGLELIST&&p.type!=D3DPT_TRIANGLESTRIP))return false;
        // A batched draw can span several independently animated lamps.
        // Match only the current source's palette block in bind pose. Other
        // copies keep casting even when they share the exact same mesh.
        if(p.attachmentBatch){
            const auto& group=*p.attachmentBatch;
            const auto* part=group.find(shell.lampSourceId);
            if(!part||part->first+group.triangles>p.count)return false;
            const D3DVERTEXELEMENT9* elements=nullptr;UINT count=0;
            PointPositions positions;
            Batch::LampTriangles triangles;
            if(!declarationCache.get(p.decl,elements,count)||
               !pointBindPositions(p,elements,count,positions,*part->attachment)||
               !StaticShadowDedup::makeTriangles(positions,p.mesh().indices,p.mesh().indexed,p.count,false,triangles,4096)||
               triangles.size()!=p.count)return false;
            triangles.erase(triangles.begin()+part->first+group.triangles,triangles.end());
            triangles.erase(triangles.begin(),triangles.begin()+part->first);
            const auto matched=NorthlightWmoLampShadow::matching(*shell.lampTriangles,triangles,false);
            if(std::none_of(matched.begin(),matched.end(),[](bool hit){return hit;}))return false;
            std::vector<bool> excluded(p.count,false);
            std::copy(matched.begin(),matched.end(),excluded.begin()+part->first);
            NorthlightPointShadow::casterRuns(excluded,remaining);
            return true;
        }
        // Placed geometry is stored in bind pose. Only an exact palette and
        // triangle witness for this instance can match it before skinning.
        const bool attached=p.attachment&&p.attachment->sourceId==shell.lampSourceId;
        constexpr float pad=NorthlightWmoLampShadow::MaxRoundTripTolerance;
        if(!attached&&p.pointBounds.valid){const auto& b=p.pointBounds;const float lo[]={shell.boundsLow.x,shell.boundsLow.y,shell.boundsLow.z},hi[]={shell.boundsHigh.x,shell.boundsHigh.y,shell.boundsHigh.z};
            for(unsigned k=0;k<3;++k)if(b.high[k]<lo[k]-pad||b.low[k]>hi[k]+pad)return false;}
        ++pointCold.placedShellChecks;
        CpuScope work(NorthlightQuality::renderProfile(quality)?&pointCold.placedShell:nullptr);
        auto* cached=!attached&&world&&index<world->entries.size()?&world->entries[index]:nullptr;
        if(cached&&cached->valid&&outsideShell(*cached,shell)){++pointCold.placedBoxRejects;return false;}
        const auto program=actorPrograms.find(p.originalShader);const D3DVERTEXELEMENT9* elements=nullptr;UINT count=0;
        if(program==actorPrograms.end()||!program->second||!declarationCache.get(p.decl,elements,count))return false;
        const bool cache=!memoryPressure&&p.shared&&count<=MAXD3DDECLLENGTH+1;
        pointCold.placedCacheable+=cache;
        // Identity proves immutable geometry and shader contents. Reuse also
        // requires the exact current layout, palette and camera basis.
        if(cache&&!attached&&std::memcmp(placedShellView.data(),context.inverseView,sizeof context.inverseView)){
            std::copy_n(context.inverseView,placedShellView.size(),placedShellView.begin());
            placedShellSlots.clear();
            ++pointCold.placedViewResets;
        }
        // A compact prefilter keeps unrelated weak references and large
        // declarations cold. Collisions and reused addresses still go through
        // every lifetime, layout, program and constant check below.
        const auto tag=reinterpret_cast<std::uintptr_t>(p.shared.get())^
                       (reinterpret_cast<std::uintptr_t>(shell.lampTriangles.get())<<3);
        if(cache){
            const auto slot=placedShellSlots.find(tag,frames,[&](size_t i){
                const auto& memo=placedShellMemo[i];
                if(memo.attached!=attached||memo.declarationCount!=count||memo.topology!=p.type||
                   memo.mesh.lock()!=p.shared||memo.shell.lock()!=shell.lampTriangles||
                   memo.program.lock()!=program->second||
                   std::memcmp(memo.declaration.data(),elements,count*sizeof(*elements)))return false;
                if(!memo.constants.empty()&&std::memcmp(memo.constants.data(),p.constants+4*memo.firstRow,memo.constants.size()*sizeof(float))){
                    ++pointCold.placedPaletteMisses;
                    return false;
                }
                return true;
            });
            if(slot!=PlacedShellCapacity){
                const auto& memo=placedShellMemo[slot];
                ++pointCold.placedShellHits;
                if(memo.matched)remaining=memo.runs;
                return memo.matched;
            }
        }
        PointWorldTriangles::Entry transient;
        if(cached&&!cached->built&&p.count>world->trianglesLeft)cached=nullptr;
        auto& geometry=cached?*cached:transient;
        const PointWorldTriangles::Key key{program->second,tag,cache,attached};
        if(geometry.built)++pointCold.placedWorldHits;
        else{
            ++pointCold.placedWorldBuilds;
            if(cached)world->trianglesLeft-=p.count;
            if(cached&&world->parallel&&count<=MAXD3DDECLLENGTH+1&&world->builds.size()<PointWorldTriangles::MaxBatch){
                try{
                    world->builds.emplace_back();
                    auto& task=world->builds.back();
                    task.index=index;task.replay=&p;task.key=key;task.count=count;
                    std::copy_n(elements,count,task.layout);
                    return false; // Provisional caster until pointFinishShellBuilds.
                }catch(const std::bad_alloc&){} // Use the ordinary path.
            }
            CpuScope transform(NorthlightQuality::renderProfile(quality)?&pointCold.placedWorld:nullptr);
            PointPositions transientPositions;
            pointBuildWorld(geometry,p,*program->second,elements,count,context.inverseView,world?world->positions:transientPositions,attached);
        }
        return pointMatchShell(p,shell,remaining,geometry,key,elements,count);
    }
    bool pointMatchShell(const Replay& p,const Batch& shell,PointReplayRuns& remaining,
            const PointWorldTriangles::Entry& geometry,const PointWorldTriangles::Key& key,
            const D3DVERTEXELEMENT9* elements,UINT count){
        if(!geometry.valid)return false;
        bool matched=false;
        if(outsideShell(geometry,shell)){
            ++pointCold.placedBoxRejects;
        }else{
            const auto excluded=NorthlightWmoLampShadow::matching(*shell.lampTriangles,geometry.triangles,!key.attached);
            matched=std::any_of(excluded.begin(),excluded.end(),[](bool hit){return hit;});
            if(matched)NorthlightPointShadow::casterRuns(excluded,remaining);
        }
        if(key.cache)try {
            auto runs=matched?remaining:PointReplayRuns{};
            const auto rows=key.attached?NorthlightActorDeformation::PositionRows{0,0}:
                NorthlightActorDeformation::worldPositionRows(*key.program,p.mesh(),elements,count,p.constants);
            std::vector<float> constants(p.constants+4*rows.first,p.constants+4*rows.end);
            const auto slot=placedShellSlots.insert(key.tag,frames);
            auto& memo=placedShellMemo[slot];
            memo.mesh=p.shared;memo.shell=shell.lampTriangles;memo.program=key.program;
            memo.topology=p.type;memo.declarationCount=count;memo.matched=matched;memo.attached=key.attached;
            std::copy_n(elements,count,memo.declaration.begin());
            memo.firstRow=rows.first;memo.constants=std::move(constants);
            memo.runs=std::move(runs);
        }catch(const std::bad_alloc&){} // Matching already succeeded without the cache.
        return matched;
    }
    void pointFinishShellBuilds(PointWorldTriangles& world,const Batch& shell,PointLampSplits& splits){
        const auto& tasks=world.builds;
        if(tasks.empty())return;
        // Each replay is classified once per lamp. Its immutable mesh and
        // constants stay alive through the join. Only the owner touches D3D,
        // the match cache and the ordered face lists.
        {
            CpuScope transform(NorthlightQuality::renderProfile(quality)?&pointCold.placedWorld:nullptr);
            const auto result=NorthlightJobs::parallelRanges(replayJobs_,tasks.size(),3,[&](size_t first,size_t end){
                PointPositions scratch;
                for(size_t n=first;n<end;++n){
                    const auto& t=tasks[n];
                    auto& entry=world.entries[t.index];
                    if(!entry.built)pointBuildWorld(entry,*t.replay,*t.key.program,t.layout,t.count,context.inverseView,scratch,false);
                }
            });
            if(result.parallel)pointCold.placedParallel+=unsigned(tasks.size());
            pointCold.placedOnWorkers+=unsigned(result.onWorkers);
        }
        CpuScope finish(NorthlightQuality::renderProfile(quality)?&pointCold.placedShell:nullptr);
        std::array<size_t,PointWorldTriangles::MaxBatch> removed;
        auto end=removed.begin();
        for(const auto& t:tasks){
            PointReplayRuns remaining;
            if(!pointMatchShell(*t.replay,shell,remaining,world.entries[t.index],t.key,t.layout,t.count))continue;
            if(remaining.empty())*end++=t.index;
            else splits.emplace(t.index,std::move(remaining));
        }
        if(end!=removed.begin())for(auto& face:pointReplayCandidates)
            face.erase(std::remove_if(face.begin(),face.end(),[&](size_t i){
                return std::find(removed.begin(),end,i)!=end;
            }),face.end());
        world.builds.clear();
    }
    PointLampReplay pointLampReplay(const NorthlightLocalLights::Light& light,const std::vector<size_t>& owned){
        PointLampReplay lamp;
        if(owned.empty()){
            lamp.native=equipmentLights.fixture(light.sourceId);
            return lamp;
        }
        lamp.placed=batches[owned.front()];
        if(owned.size()==1)return lamp;
        CpuScope work(NorthlightQuality::renderProfile(quality)?&pointCold.mergeShell:nullptr);
        if(!memoryPressure)for(const auto& memo:placedLampMemo){
            if(memo.generation!=meshGeneration||memo.parts!=owned)continue;
            ++pointCold.mergeShellHits;
            lamp.placed=memo.shell;
            return lamp;
        }
        ++pointCold.mergeShellBuilds;
        auto triangles=std::make_shared<Batch::LampTriangles>();
        for(size_t i:owned){
            const auto& part=batches[i];
            triangles->insert(triangles->end(),part.lampTriangles->begin(),part.lampTriangles->end());
            auto& lo=lamp.placed.boundsLow;
            auto& hi=lamp.placed.boundsHigh;
            lo={std::min(lo.x,part.boundsLow.x),std::min(lo.y,part.boundsLow.y),std::min(lo.z,part.boundsLow.z)};
            hi={std::max(hi.x,part.boundsHigh.x),std::max(hi.y,part.boundsHigh.y),std::max(hi.z,part.boundsHigh.z)};
        }
        lamp.placed.count=UINT(triangles->size());
        lamp.placed.lampTriangles=std::move(triangles);
        if(!memoryPressure)try {
            auto parts=owned;
            auto& memo=placedLampMemo[placedLampNext++%placedLampMemo.size()];
            memo={meshGeneration,std::move(parts),lamp.placed};
        }catch(const std::bad_alloc&){} // The merged shell remains valid for this refresh.
        return lamp;
    }
    bool pointKeepLampReplay(size_t index,const NorthlightLocalLights::Light& light,PointLampReplay& lamp,PointLampSplits& splits,PointWorldTriangles* world){
        PointReplayRuns remaining;
        if(!(lamp.placed.lampTriangles&&pointOwnShell(*replays[index],lamp.placed,remaining,world,index))&&
           !(lamp.native&&pointOwnNativeShell(*replays[index],light,remaining,lamp)))return true;
        if(remaining.empty())return false;
        splits.emplace(index,std::move(remaining));
        return true;
    }
