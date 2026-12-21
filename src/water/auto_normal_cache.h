#pragma once
#include "auto_normal_memory.h"
#include "quality_settings.h"
#include "material_height.h"
#include "material_profile.h"
#include "material_map_persistence.h"
#include <unordered_map>

// Generated maps and retained source references have separate bounded budgets.
// Source references prevent pointer reuse; they are not duplicate GPU copies.
class NorthlightAutoNormalCache {
    friend struct MaterialDiskGpuTestAccess;
    static constexpr unsigned MaxEntries=256;
    struct Entry {
        IDirect3DTexture9* source;
        IDirect3DTexture9* normal;
        std::uint64_t bytes,sourceBytes,used,version;
        unsigned frame,lastUsedFrame;
        bool mutableSource,model;
        UINT width,height;
        unsigned visits=0,history=0;
        void finishFrame(){
            history=visits+(history>>1);
            visits=0;
        }
    };
    IDirect3DDevice9* d;
    NorthlightMaterialProfile* profile=nullptr;
    std::unique_ptr<NorthlightMaterialMapPersistence> disk;
    NorthlightStateBlockPool states;
    std::vector<Entry> entries;
    std::unordered_map<IDirect3DBaseTexture9*,size_t> lookup[2];
    IDirect3DTexture9* leased[8]={};unsigned leaseCounts[8]={},leaseOverflow=0;
    size_t recent=0;
    bool borrowed[8]{};
    // A held model normally finishes before eviction. If a reset or a
    // revision change arrives first, transfer the entry's owned reference
    // to the outstanding leases. Overflow leases always own a reference.
    void retireMap(IDirect3DTexture9*& map){
        if(!map)return;
        for(unsigned i=0;i<8;++i)if(leased[i]==map&&borrowed[i]){
            borrowed[i]=false;map=nullptr;return;
        }
        drop(map);
    }
    IDirect3DPixelShader9* generators[2][2]={}; // [legacy / filtered][world / model]
    std::uint64_t bytes=0,sourceBytes=0,clock=0,budget=32ull<<20;
    static constexpr unsigned GenerationLimit=2,AttemptLimit=8;
    struct SpareTarget { IDirect3DTexture9* texture=nullptr; UINT width=0,height=0; std::uint64_t bytes=0; };
    std::array<SpareTarget,4> spares{};
    std::uint64_t spareBytes=0;
    struct RequestedTarget {UINT width,height;};
    std::array<RequestedTarget,GenerationLimit> requests{};
    unsigned requestCount=0;
    void requestTarget(UINT width,UINT height){
        if(requestCount<requests.size())requests[requestCount++]={width,height};
    }
    unsigned nextSpare=0,preparedHits=0,prepareBackoff=0;
    bool prepareTargets=false;
    void releaseSpare(SpareTarget& spare){
        spareBytes-=spare.bytes;
        drop(spare.texture);
        spare={};
    }
    void clearSpares(){
        for(auto& spare:spares)releaseSpare(spare);
        requestCount=0;
    }
    HRESULT createTarget(UINT width,UINT height,IDirect3DTexture9** target){
        return d->CreateTexture(width,height,0,D3DUSAGE_RENDERTARGET|D3DUSAGE_AUTOGENMIPMAP,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,target,nullptr);
    }
    IDirect3DTexture9* takeSpare(UINT width,UINT height){
        for(auto& spare:spares)if(spare.width==width&&spare.height==height){
            auto* target=spare.texture;
            spare.texture=nullptr;
            releaseSpare(spare);
            ++preparedHits;
            return target;
        }
        return nullptr;
    }
    unsigned generated=0,builds=0,hits=0,evictions=0,allocations=0,reuses=0;
    struct Refusal {IDirect3DTexture9* source=nullptr;std::uint64_t version=0;bool model=false;};
    Refusal refusals[16];unsigned attempts=0,attemptDeferred=0,refusalHits=0;
    void clearRefusals(){for(auto& refusal:refusals)drop(refusal.source);attempts=0;}
    unsigned generationDeferred=0,budgetRejected=0,visibleDeferred=0,diskPending=0,descriptionRejected=0;
    unsigned polarity=0,details=75,balance=50,frame=0;bool filtered=true,memoryPressure=false,visibleWorkingSet=false;
    UINT vertexConstantCapacity=0; // Immutable for this device, including Reset.
    bool protectedOldest(const Entry& oldest){
        if(!oldest.normal||frame-oldest.lastUsedFrame>1)return false;
        // Touches, erasures and new current-frame entries preserve this proof.
        // An unknown/mixed-age set keeps the original per-miss LRU check.
        visibleWorkingSet=std::all_of(entries.begin(),entries.end(),[&](const Entry& e){return frame-e.lastUsedFrame<=1;});
        return true;
    }
    void erase(size_t index){
        auto& e=entries[index];lookup[e.model].erase(e.source);bytes-=e.bytes;sourceBytes-=e.sourceBytes;drop(e.source);retireMap(e.normal);
        if(index+1<entries.size()){e=entries.back();lookup[e.model].find(e.source)->second=index;}
        entries.pop_back();recent=entries.size();
    }
    bool reusable(const Entry& entry,UINT width,UINT height){
        if(entry.width!=width||entry.height!=height)return false;
        auto* normal=entry.normal;
        if(!normal)return false;
        // A fixed lease table avoids allocation on hits; overflow disables recycling.
        if(leaseOverflow)return false;for(auto* texture:leased)if(texture==normal)return false;
        // A caller may have bound a borrowed map without taking a lease.
        for(DWORD stage=0;stage<21;++stage){IDirect3DBaseTexture9* bound=nullptr;
            const HRESULT hr=d->GetTexture(stage<16?stage:stage==20?D3DDMAPSAMPLER:D3DVERTEXTEXTURESAMPLER0+stage-16,&bound);
            const bool same=bound==normal;drop(bound);if(FAILED(hr)||same)return false;}
        for(unsigned i=0;i<4;++i){IDirect3DSurface9* target=nullptr;const HRESULT hr=d->GetRenderTarget(i,&target);
            if(FAILED(hr)){if(hr!=D3DERR_NOTFOUND)return false;continue;}
            IDirect3DTexture9* container=nullptr;if(target)target->GetContainer(IID_IDirect3DTexture9,reinterpret_cast<void**>(&container));
            const bool same=container==normal;drop(container);drop(target);if(same)return false;}
        return true;
    }
    // On the classic driver a mid-scene RT allocation can drain prior draws.
    // Match the two builds allowed in a frame without changing their order.
    void prepareTarget(UINT width,UINT height){
        unsigned matching=0;
        SpareTarget* slot=nullptr;
        for(auto& spare:spares){
            if(spare.width==width&&spare.height==height)++matching;
            if(!spare.texture)slot=&spare;
        }
        if(matching>=GenerationLimit||(!slot&&matching))return;
        if(!slot)slot=&spares[nextSpare++%spares.size()];
        const auto cost=NorthlightAutoNormalMemory::mipBytes(D3DFMT_A8R8G8B8,width,height,0);
        if(bytes+spareBytes-slot->bytes+cost>budget)return;
        releaseSpare(*slot);
        IDirect3DTexture9* target=nullptr;
        if(FAILED(createTarget(width,height,&target))){prepareBackoff=60;return;}
        *slot={target,width,height,cost};
        spareBytes+=cost;
        ++allocations;
    }
public:
    // Leases must end before the cache owner is destroyed.
    class Lease {
        friend class NorthlightAutoNormalCache;
        NorthlightAutoNormalCache* owner=nullptr;IDirect3DTexture9* texture=nullptr;unsigned slot=8;
        Lease(NorthlightAutoNormalCache& cache,IDirect3DTexture9* normal,bool resident=false):owner(&cache),texture(normal){
            if(!texture)return;
            for(unsigned i=0;i<8;++i)if(owner->leased[i]==texture){++owner->leaseCounts[i];slot=i;return;}
            for(unsigned i=0;i<8;++i)if(!owner->leased[i]){
                if(!resident)texture->AddRef();
                owner->borrowed[i]=resident;
                owner->leased[i]=texture;owner->leaseCounts[i]=1;slot=i;return;
            }
            texture->AddRef();++owner->leaseOverflow;
        }
        void release(){
            if(!texture)return;
            if(slot<8){
                if(--owner->leaseCounts[slot]){texture=nullptr;return;}
                owner->leased[slot]=nullptr;
                if(owner->borrowed[slot]){owner->borrowed[slot]=false;texture=nullptr;return;}
            }else --owner->leaseOverflow;
            drop(texture);
        }
    public:
        Lease()=default;Lease(const Lease&)=delete;Lease& operator=(const Lease&)=delete;
        Lease(Lease&& other)noexcept{std::swap(owner,other.owner);std::swap(texture,other.texture);std::swap(slot,other.slot);}
        Lease& operator=(Lease&& other)noexcept{if(this!=&other){release();owner=other.owner;texture=other.texture;slot=other.slot;other.texture=nullptr;}return *this;}
        ~Lease(){release();}
        IDirect3DTexture9* get()const{return texture;}
        explicit operator bool()const{return texture!=nullptr;}
    };
    explicit NorthlightAutoNormalCache(IDirect3DDevice9* device):d(device),states(device){refreshBudget();}
    void enableTargetPreparation(bool enabled){prepareTargets=enabled;if(!enabled)clearSpares();}
    void prepareAfterPresent(){
        for(unsigned i=0;i<requestCount&&!prepareBackoff;++i)prepareTarget(requests[i].width,requests[i].height);
        requestCount=0;
    }
    void setProfiler(NorthlightMaterialProfile* p){profile=p;}
    void setPersistentCache(const std::filesystem::path& path,const char* backend,const char* identity=nullptr,bool asyncReadback=false){try{disk=std::make_unique<NorthlightMaterialMapPersistence>(d,path,backend,identity,asyncReadback);disk->allowReadbackReuse(!memoryPressure);}catch(...){logf("MATERIAL_DISK unavailable; memory cache retained");}}
    ~NorthlightAutoNormalCache(){reset();for(auto& mode:generators)for(auto*& generator:mode)drop(generator);}
    void reset(){prepareBackoff=0;clearSpares();clearRefusals();if(disk)disk->reset();states.clear();for(auto& e:entries){drop(e.source);retireMap(e.normal);}entries.clear();for(auto& index:lookup)index.clear();recent=0;bytes=sourceBytes=0;visibleWorkingSet=false;}
    void configure(const NorthlightQuality::Settings& s){
        const bool nextFiltered=s.autoNormalFilter!=0;
        if(polarity==s.autoHeightPolarity&&details==s.autoHeightDetails&&balance==s.autoHeightBalance&&filtered==nextFiltered)return;
        reset();polarity=s.autoHeightPolarity;details=s.autoHeightDetails;balance=s.autoHeightBalance;filtered=nextFiltered;
    }
    // A forced downshift can cover several thousand draws with the maps
    // of a few actors. A late one-off draw must not displace a whole crowd
    // simply because it comes last in the opaque pass. Rank only at a hard
    // cut, never evict a visible map to admit a new one during normal draws.
    void trimResidentMaps(){
        if(bytes<=budget)return;
        const bool weighted=!memoryPressure&&budget>=(96ull<<20);
        std::array<unsigned,MaxEntries> order;
        for(unsigned i=0;i<entries.size();++i)order[i]=i;
        const auto rank=[&](unsigned i,unsigned j){
            const auto& a=entries[i];
            const auto& b=entries[j];
            if(weighted){
                const bool liveA=a.normal&&frame-a.lastUsedFrame<=1;
                const bool liveB=b.normal&&frame-b.lastUsedFrame<=1;
                if(liveA!=liveB)return !liveA;
                if(liveA){
                    const auto left=(std::uint64_t(a.history)+a.visits)*b.bytes;
                    const auto right=(std::uint64_t(b.history)+b.visits)*a.bytes;
                    if(left!=right)return left<right;
                }
            }
            return a.used<b.used;
        };
        std::sort(order.begin(),order.begin()+entries.size(),rank);
        auto remaining=bytes;
        unsigned n=0;
        while(remaining>budget)remaining-=entries[order[n++]].bytes;
        // erase() moves the tail. Descending slots keep every pending
        // removal valid, including entries that still have a borrowed lease.
        std::sort(order.begin(),order.begin()+n);
        while(n){erase(order[--n]);++evictions;}
    }
    void refreshBudget(){
        MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;
        const auto previous=budget;const bool sampled=!memoryPressure&&GlobalMemoryStatusEx(&memory);
        const auto textureAvailable=sampled&&memory.ullAvailVirtual>=(1024ull<<20)?d->GetAvailableTextureMem():0;
        budget=sampled?NorthlightAutoNormalMemory::budget(memory.ullAvailVirtual,budget,textureAvailable):32ull<<20;
        if(bytes+spareBytes>budget)clearSpares();
        trimResidentMaps();
        if(previous!=budget)logf("AUTONORMAL_BUDGET frame=%u oldMiB=%llu newMiB=%llu availableVirtualMiB=%llu sampled=%u pressure=%u cached=%zu bytes=%llu",frame,(unsigned long long)(previous>>20),(unsigned long long)(budget>>20),(unsigned long long)(memory.ullAvailVirtual>>20),unsigned(sampled),unsigned(memoryPressure),entries.size(),(unsigned long long)bytes);
    }
    void setMemoryPressure(bool on){memoryPressure=on;if(on)clearSpares();refreshBudget();states.clear();if(disk){disk->allowReadbackReuse(!on);if(on)disk->trimUploads();}}
    void trimMemory(){clearSpares();refreshBudget();states.clear();if(disk)disk->trimUploads();}
    void endFrame(){
        if(prepareBackoff)--prepareBackoff;
        clearRefusals();
        for(size_t i=entries.size();i--;){
            if(entries[i].normal)entries[i].finishFrame();
            else erase(i);
        }
        if(disk)disk->endFrame();
        generated=0;visibleWorkingSet=false;
        if(memoryPressure)states.clear();
        if(++frame%60==0)refreshBudget();
    }
    void report(){if(disk)disk->report();const size_t pending=std::count_if(entries.begin(),entries.end(),[](const Entry& e){return !e.normal;});logf("AUTONORMAL cached=%zu bytes=%llu generated=%u hits=%u evicted=%u sourceBytes=%llu budgetMiB=%llu allocations=%u reused=%u generationDeferred=%u budgetRejected=%u visibleDeferred=%u diskPending=%u descriptionRejected=%u pendingCache=%zu attemptDeferred=%u refusalHits=%u preparedHits=%u spareBytes=%llu",entries.size()-pending,(unsigned long long)bytes,builds,hits,evictions,(unsigned long long)sourceBytes,(unsigned long long)(budget>>20),allocations,reuses,generationDeferred,budgetRejected,visibleDeferred,diskPending,descriptionRejected,pending,attemptDeferred,refusalHits,preparedHits,(unsigned long long)spareBytes);}
    Lease acquire(IDirect3DBaseTexture9* source,bool model=false){return Lease(*this,resolve(source,model));}
    // A miss cannot start a build once either allowance is exhausted. Hits
    // still go through resolve so writes and disk-pending entries are checked.
    bool cannotAdmit(IDirect3DBaseTexture9* source,bool model)const{
        return !source||((generated>=GenerationLimit||attempts>=AttemptLimit)&&lookup[model].find(source)==lookup[model].end());
    }
    // A held stage-zero binding is only an identity. A resident entry owns
    // both resources. Misses and stale entries need an owned device read
    // before resolve can evict, generate or bind anything.
    bool acquireHeldModel(IDirect3DBaseTexture9* bound,Lease& result){
        if(!bound)return false;
        const auto i=findSource(bound,true);
        if(i==entries.size())return false;
        const auto& entry=entries[i];
        if(!entry.normal||!currentSource(entry,NorthlightMaterialHeight::version(entry.source)))return false;
        ++clock;
        result=Lease(*this,touchSource(i),true);
        return true;
    }
private:
    size_t findSource(IDirect3DBaseTexture9* base,bool model)const{
        if(recent<entries.size()&&entries[recent].source==base&&entries[recent].model==model)return recent;
        const auto found=lookup[model].find(base);
        return found==lookup[model].end()?entries.size():found->second;
    }
    bool currentSource(const Entry& e,std::uint64_t revision)const{
        return revision==e.version&&!(e.mutableSource&&!e.version&&frame-e.frame>=30);
    }
    IDirect3DTexture9* touchSource(size_t i){
        auto& e=entries[i];recent=i;e.lastUsedFrame=frame;
        if(!e.normal){++diskPending;if(profile)profile->count(NorthlightMaterialProfile::NormalMiss);return nullptr;}
        if(e.visits<65535)++e.visits;
        e.used=clock;++hits;if(profile)profile->count(NorthlightMaterialProfile::NormalHit);
        return e.normal;
    }
public:
    IDirect3DTexture9* resolve(IDirect3DBaseTexture9* base,bool model=false){
        using P=NorthlightMaterialProfile;P::Scope timing(profile,P::NormalCache);
        if(!base)return nullptr;
        const auto i=findSource(base,model);
        auto it=entries.begin()+i;
        // Entries retain the proven 2D source. Only a new resource needs a
        // type query; version and mutable-source checks still run on every hit.
        IDirect3DTexture9* source=nullptr;
        if(it!=entries.end())source=it->source;
        else{if(base->GetType()!=D3DRTYPE_TEXTURE)return nullptr;source=static_cast<IDirect3DTexture9*>(base);}
        ++clock;const auto revision=NorthlightMaterialHeight::version(source);
        if(it!=entries.end()){
            if(currentSource(*it,revision))return touchSource(i);
            erase(i);
        }
        if(profile)profile->count(P::NormalMiss);
        if(generated>=GenerationLimit){++generationDeferred;return nullptr;}
        // Bound failed work too. Retaining this small frame-local source set
        // prevents pointer reuse; a write revision still retries immediately.
        // At most eight attempts exist per frame. Keep every attempted key;
        // pointer-bit collisions must not spend another cold turn on a repeat.
        for(unsigned i=0;i<attempts;++i){const auto& refusal=refusals[i];
            if(refusal.source==source&&refusal.version==revision&&refusal.model==model){++refusalHits;return nullptr;}}
        if(attempts>=AttemptLimit){++attemptDeferred;return nullptr;}auto& refusal=refusals[attempts++];
        drop(refusal.source);source->AddRef();refusal={source,revision,model};
        timing.next(P::NormalBuild);
        D3DSURFACE_DESC desc{};if(FAILED(source->GetLevelDesc(0,&desc))||!desc.Width||!desc.Height||(desc.Usage&D3DUSAGE_DEPTHSTENCIL)){++descriptionRejected;return nullptr;}
        // A 32 MiB pressure cache holds just 24 full mip chains at 512².
        // Keep hot maps through a pressure transition. Admit new maps at
        // a smaller size so a camera turn can retain up to 96 distinct maps.
        const UINT edge=memoryPressure?256u:512u;
        const UINT width=std::min(desc.Width,edge),height=std::min(desc.Height,edge);
        timing.work(uint64_t(width)*height);
        const UINT sourceLevels=source->GetLevelCount();
        const std::uint64_t cost=NorthlightAutoNormalMemory::mipBytes(D3DFMT_A8R8G8B8,width,height,0),sourceCost=NorthlightAutoNormalMemory::mipBytes(desc.Format,desc.Width,desc.Height,sourceLevels);
        constexpr std::uint64_t sourceBudget=128ull<<20;if(cost>budget||sourceCost>sourceBudget){++budgetRejected;return nullptr;}
        // Zero-use pending entries are evicted before any usable map.
        auto remember=[&](IDirect3DTexture9* normal,std::uint64_t storedBytes){
            source->AddRef();try{entries.push_back({source,normal,storedBytes,sourceCost,normal?clock:0,revision,frame,frame,(desc.Usage&(D3DUSAGE_DYNAMIC|D3DUSAGE_RENDERTARGET))!=0||(desc.Pool==D3DPOOL_DEFAULT&&sourceLevels==1),model,width,height,normal?1u:0u});
                try{lookup[model].emplace(source,entries.size()-1);}catch(...){entries.pop_back();throw;}
            }catch(...){source->Release();drop(normal);return static_cast<IDirect3DTexture9*>(nullptr);}recent=entries.size()-1;bytes+=storedBytes;sourceBytes+=sourceCost;if(!normal)visibleWorkingSet=false;return normal;
        };
        // Do not snapshot/hash a disk source that the visible working set cannot admit.
        if(!entries.empty()&&(bytes+cost>budget||sourceBytes+sourceCost>sourceBudget||entries.size()>=MaxEntries)){
            if(visibleWorkingSet){++visibleDeferred;return nullptr;}
            const auto oldest=std::min_element(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){return a.used<b.used;});
            if(protectedOldest(*oldest)){++visibleDeferred;return nullptr;}
        }
        if(prepareTargets&&!memoryPressure&&!prepareBackoff)requestTarget(width,height);
        NorthlightMaterialMapPersistence::Probe persisted;
        if(disk){try{persisted=disk->probe(source,desc,model,polarity,details,balance,revision,filtered,edge);}catch(...){}}
        if(persisted.status==NorthlightMaterialMapPersistence::Status::Pending){
            // Reuse this frame's deferral through the same bounded source index.
            // A null map expires at endFrame; ready jobs are retried next frame.
            // Never evict a usable map merely to remember a pending request.
            if(entries.size()<MaxEntries&&sourceBytes+sourceCost<=sourceBudget)remember(nullptr,0);
            ++diskPending;return nullptr;
        }
        struct Recycled {IDirect3DTexture9* texture=nullptr;~Recycled(){drop(texture);}} recycled;
        while(!entries.empty()&&(bytes+cost>budget||sourceBytes+sourceCost>sourceBudget||entries.size()>=MaxEntries)){
            auto oldest=std::min_element(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){return a.used<b.used;});
            // Keep the visible working set stable when it exceeds the budget.
            // New maps wait until an LRU entry was unused for a complete frame.
            if(protectedOldest(*oldest)){++visibleDeferred;return nullptr;}
            // Reuse only an evicted, unbound map that no pending draw borrows.
            if(!recycled.texture&&reusable(*oldest,width,height)){recycled.texture=oldest->normal;oldest->normal=nullptr;}
            erase(size_t(oldest-entries.begin()));++evictions;
        }
        // Native D3D9's fixed-function draw can clear programmable VS constants
        // beyond those restored by an ALL state block. Preserve the bank on builds.
        // UpdateSurface and mip generation do not change device bindings/constants.
        const bool restored=persisted.status==NorthlightMaterialMapPersistence::Status::Hit;
        struct VertexConstants {IDirect3DDevice9* device;float values[256*4]={};UINT count=0;~VertexConstants(){if(count)device->SetVertexShaderConstantF(0,values,count);}} vertex{d};
        if(!restored){
            if(!vertexConstantCapacity){D3DCAPS9 caps{};if(FAILED(d->GetDeviceCaps(&caps)))return nullptr;vertexConstantCapacity=std::min<UINT>(caps.MaxVertexShaderConst,256u);}
            const UINT count=vertexConstantCapacity;if(!count||FAILED(d->GetVertexShaderConstantF(0,vertex.values,count)))return nullptr;vertex.count=count;
        }
        SavedState saved(restored?nullptr:d,&states);if(!restored&&!saved.ok)return nullptr;
        static const DWORD* const programs[2][2]={{kAutoNormalLegacyShader,kAutoNormalModelLegacyShader},{kAutoNormalShader,kAutoNormalModelShader}};
        auto*& selected=generators[filtered][model];
        if(!restored&&!selected&&FAILED(d->CreatePixelShader(programs[filtered][model],&selected)))return nullptr;
        IDirect3DTexture9* normal=recycled.texture;recycled.texture=nullptr;IDirect3DSurface9* target=nullptr;
        if(normal)++reuses;
        else{
            if(spareBytes)normal=takeSpare(width,height);
            if(spareBytes&&bytes+spareBytes+cost>budget)clearSpares();
            if(!normal){if(FAILED(createTarget(width,height,&normal)))return nullptr;++allocations;}
        }
        if(restored){if(!disk->upload(persisted,normal,width,height)){drop(normal);return nullptr;}}
        else {
        if(FAILED(normal->GetSurfaceLevel(0,&target))){drop(normal);return nullptr;}
        d->SetDepthStencilSurface(nullptr);for(unsigned i=1;i<4;++i)d->SetRenderTarget(i,nullptr);
        const HRESULT bound=d->SetRenderTarget(0,target);drop(target);if(FAILED(bound)){drop(normal);return nullptr;}
        D3DVIEWPORT9 vp={0,0,width,height,0,1};d->SetViewport(&vp);
        for(auto state:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_ALPHATESTENABLE,D3DRS_STENCILENABLE,D3DRS_FOGENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_DITHERENABLE})d->SetRenderState(state,FALSE);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,15);d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        d->SetTexture(0,source);d->SetVertexShader(nullptr);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);d->SetPixelShader(selected);
        for(auto state:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})d->SetSamplerState(0,state,D3DTEXF_LINEAR);
        d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,FALSE);
        d->SetSamplerState(0,D3DSAMP_MAXMIPLEVEL,0);d->SetSamplerState(0,D3DSAMP_MIPMAPLODBIAS,0);
        d->SetSamplerState(0,D3DSAMP_ADDRESSU,model?D3DTADDRESS_CLAMP:D3DTADDRESS_WRAP);d->SetSamplerState(0,D3DSAMP_ADDRESSV,model?D3DTADDRESS_CLAMP:D3DTADDRESS_WRAP);
        // Model relief uses only profile.z (polarity); its shader derives local detail from the source.
        NorthlightMaterialHeight::Image image;std::array<float,4> heightProfile;
        {P::Scope read(profile,P::HeightRead);if(persisted.status==NorthlightMaterialMapPersistence::Status::Miss)heightProfile=persisted.profile;else heightProfile=model?NorthlightMaterialHeight::profile(image,polarity,details,balance):NorthlightMaterialHeight::textureProfile(source,polarity,details,balance);}
        const float texel[]={1.f/width,1.f/height,5.f,0};d->SetPixelShaderConstantF(0,texel,1);d->SetPixelShaderConstantF(1,heightProfile.data(),1);
        struct V {float x,y,z,w,u,v;};const V quad[]={{-.5f,-.5f,0,1,0,0},{width-.5f,-.5f,0,1,1,0},{-.5f,height-.5f,0,1,0,1},{width-.5f,height-.5f,0,1,1,1}};
        {P::Scope draw(profile,P::NormalBuild,0,true);draw.work(uint64_t(width)*height);if(FAILED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(V)))){drop(normal);return nullptr;}}
        }
        {P::Scope mips(profile,P::Mips,0,true);normal->SetAutoGenFilterType(D3DTEXF_LINEAR);normal->GenerateMipSubLevels();}
        if(disk&&!restored)try{disk->capture(persisted,normal,width,height);}catch(...){}
        normal=remember(normal,cost);if(normal){++generated;if(!restored)++builds;}return normal;
    }
};
