#pragma once
#include <array>
#include <cstring>

// One private M2 pixel constant bank and its changed stage-14 sampler states.
// The mirror exposes the logical game values while the backend retains the
// material values. Ordinary draws and state observers must drain first.
struct MaterialRunState {
    // Retention stays opt-in. The dense and rotating experiments require
    // the packaged Win32 DXVK command stream.
    enum class Mode { Off, Bank, Deltas, Dense, Rotate };
    static Mode select(bool retain,bool x86Dxvk,bool x64,const char* flag){
        if(!retain||(!x86Dxvk&&!x64))return Mode::Off;
        if(!flag)return Mode::Off;
        if(x86Dxvk&&!std::strcmp(flag,"dense"))return Mode::Dense;
        if(!std::strcmp(flag,"1"))return Mode::Bank;
        if(!std::strcmp(flag,"2"))return Mode::Deltas;
        if(x86Dxvk&&!std::strcmp(flag,"rotate"))return Mode::Rotate;
        return Mode::Off;
    }
    static bool enabled(Mode mode,unsigned previousDraws,unsigned frame){
        if(mode==Mode::Dense)return previousDraws>=1024;
        if(mode==Mode::Rotate)return (frame&16u)!=0;
        return mode!=Mode::Off;
    }
    enum Reason { Draw, Raw, Block, BankWrite, BankRead, SamplerWrite, SamplerRead,
                  DifferentMaterial, Boundary, Audit, Invalidated, ReasonCount };
    static constexpr unsigned Rows=9, Stage=14;
    struct Bindings {
        unsigned base=0,mask=0;
        std::array<float,Rows*4> original{},material{};
        std::array<D3DSAMPLERSTATETYPE,8> keys{};
        std::array<DWORD,8> oldSampler{},newSampler{};
    } values;
    IDirect3DDevice9* backend=nullptr;
#ifdef NORTHLIGHT_M2_BATCH
    // Non-owning. The backend holds this texture until a write or drain.
    IDirect3DBaseTexture9* batchNormal=nullptr;
    bool sameBatch(const Bindings& next)const{
        return values.base==next.base&&values.mask==next.mask&&
            !std::memcmp(values.material.data(),next.material.data(),Rows*16)&&
            !std::memcmp(values.original.data(),next.original.data(),Rows*16)&&
            values.keys==next.keys&&values.oldSampler==next.oldSampler&&values.newSampler==next.newSampler;
    }
#endif
    unsigned length=0,parked=0,reused=0,samplerReuses=0,unproven=0,failures=0,longest=0;
    unsigned drains[ReasonCount]={};
    unsigned movedBank=0,changedValues=0,changedOriginal=0,changedSampler=0;
    unsigned samplerTransitions=0,transitionWrites=0;
    bool busy=false,disabled=false;
    bool overlaps(unsigned first,unsigned count)const{
        return backend&&count&&first<values.base+Rows&&(first>=values.base||count>values.base-first);
    }
    bool touches(unsigned stage,D3DSAMPLERSTATETYPE type)const{
        if(!backend||stage!=Stage)return false;
        for(unsigned i=0;i<values.keys.size();++i)if((values.mask&(1u<<i))&&values.keys[i]==type)return true;
        return false;
    }
    template<class Mirror> void publish(Mirror& m,bool logical){
        const auto& v=values;
        std::memcpy(m.psFloat[v.base],logical?v.original.data():v.material.data(),Rows*16);
        std::memset(m.psFloatKnown+v.base,1,Rows);
        if(m.synced)m.synced->psFloat(v.base,Rows);
        for(unsigned i=0;i<v.keys.size();++i)if(v.mask&(1u<<i)){
            const auto key=unsigned(v.keys[i]);
            m.samplers[Stage][key]=logical?v.oldSampler[i]:v.newSampler[i];
            m.samplerKnown[Stage][key]=true;m.forget(Mirror::SamplerSlot+Stage*Mirror::SamplerTypes+key);
            if(m.synced)m.synced->sampler(Stage,key);
        }
        ++m.mutations;
    }
    template<class Mirror> bool drain(Mirror& m,Reason reason){
#ifdef NORTHLIGHT_M2_BATCH
        if(batchNormal)m.finishInstances();
#endif
        auto* device=backend;
        if(!device)return true;
        backend=nullptr;length=0;++drains[reason];busy=true;
        const auto before=m.mutations;
        bool ok=SUCCEEDED(device->SetPixelShaderConstantF(values.base,values.original.data(),Rows));
#ifdef NORTHLIGHT_M2_BATCH
        auto* retained=batchNormal;
        batchNormal=nullptr;
        const bool retryTexture=retained&&FAILED(device->SetTexture(Stage,nullptr));
        if(retryTexture)ok=false;
#endif
        for(unsigned i=0;i<values.keys.size();++i)if(values.mask&(1u<<i)){
            if(FAILED(device->SetSamplerState(Stage,values.keys[i],values.oldSampler[i])))ok=false;
        }
        busy=false;
        if(!ok||m.mutations!=before){
            // A partial or reentrant restore cannot certify the cached values.
            const bool retry=!ok&&m.mutations==before;
            disabled=true;++failures;m.invalidate();
            if(retry){
                backend=device;
#ifdef NORTHLIGHT_M2_BATCH
                if(retryTexture)batchNormal=retained;
#endif
            }
            return false;
        }
        return true;
    }
    template<class Mirror> bool claim(Mirror& m,const Bindings& next,unsigned& run,
                                     unsigned* samplerWrites,unsigned* rollbackMask){
        run=1;
        if(!backend)return false;
#ifdef NORTHLIGHT_M2_BATCH
        if(batchNormal)return false;
#endif
        const auto& v=values;
        if(busy||disabled)return false;
        if(v.base!=next.base){++movedBank;return false;}
        if(std::memcmp(v.material.data(),next.material.data(),Rows*16)){++changedValues;return false;}
        if(std::memcmp(v.original.data(),next.original.data(),Rows*16)){++changedOriginal;return false;}
        const unsigned combined=v.mask|next.mask;
        unsigned writes=0;
        for(unsigned i=0;i<v.keys.size();++i){
            const unsigned bit=1u<<i;
            if(!(combined&bit))continue;
            // Prior overrides must refer to the same slot and logical game value.
            if((v.mask&bit)&&(v.keys[i]!=next.keys[i]||v.oldSampler[i]!=next.oldSampler[i])){
                ++changedSampler;return false;
            }
            const DWORD current=v.mask&bit?v.newSampler[i]:next.oldSampler[i];
            const DWORD wanted=next.mask&bit?next.newSampler[i]:next.oldSampler[i];
            if(current!=wanted)writes|=bit;
        }
        if(writes){
            ++changedSampler;
            if(!samplerWrites||!rollbackMask)return false;
            ++samplerTransitions;
            transitionWrites+=unsigned(__builtin_popcount(writes));
        }
        if(samplerWrites)*samplerWrites=writes;
        if(rollbackMask)*rollbackMask=combined;
        run=length+1;backend=nullptr;length=0;++reused;
        samplerReuses+=unsigned(__builtin_popcount(v.mask&next.mask&~writes));
        publish(m,false);
        return true;
    }
    template<class Mirror> bool park(Mirror& m,IDirect3DDevice9* device,const Bindings& current,unsigned run){
        if(backend||busy||disabled||current.base>Mirror::PsFloat-Rows||!m.active()||!m.heldByThisThread())return false;
        // A nested pass may have rebound material state during the draw.
        if(!allKnown(m.psFloatKnown+current.base,Rows)||
           std::memcmp(m.psFloat[current.base],current.material.data(),Rows*16)){++unproven;return false;}
        for(unsigned i=0;i<current.keys.size();++i)if(current.mask&(1u<<i)){
            const auto k=unsigned(current.keys[i]);if(k>=Mirror::SamplerTypes){++unproven;return false;}
            DWORD actual=0;
            if(m.samplerKnown[Stage][k])actual=m.samplers[Stage][k];
            else{
                const auto serial=m.mutations;
                if(FAILED(device->GetSamplerState(Stage,current.keys[i],&actual))||m.mutations!=serial){++unproven;return false;}
                const auto id=Mirror::SamplerSlot+Stage*Mirror::SamplerTypes+k;
                const bool same=actual==m.samplers[Stage][k];
                if(same&&m.pending[id])m.prove(Mirror::pair(id,actual));
                m.observed(id,same);
            }
            if(actual!=current.newSampler[i]){++unproven;return false;}
        }
        values=current;length=run;if(run>longest)longest=run;
        ++parked;backend=device;publish(m,true);return true;
    }
};
