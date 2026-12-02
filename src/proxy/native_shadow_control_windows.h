#pragma once
#include "native_shadow_control.h"
#include "blp_mip_guard.h"
#include "client_code_observation.h"
#include "world_context.h"
#include <algorithm>
#include <atomic>

namespace NorthlightNativeShadowControl {
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
struct X64ShadowFields {std::uintptr_t quality=0,dirty=0,cvar=0;};
inline const X64ShadowFields& x64Fields(){
    static const X64ShadowFields fields=[]()->X64ShadowFields{
        const auto& image=NorthlightX64World::verifiedImage();
        const auto base=image.world.base;
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if(!base||!NorthlightX64World::read(base,dos)||!NorthlightX64World::read(base+dos.e_lfanew,nt))return {};
        using NorthlightX64World::CodeProof;
        // extShadowQuality registration, mode setter, dirty processing and
        // the producer's level-zero exit. The newer build inlines map cleanup.
        constexpr CodeProof original[]={
            {0x6bc148,72,UINT64_C(0x7ba88348f7a86cf1)}, {0x2675c7,21,UINT64_C(0x8b87c2c14c525390)},
            {0x267638,39,UINT64_C(0x75413e981bf90592)}, {0x26769b,24,UINT64_C(0x91a001b43a5c8ebf)}};
        constexpr CodeProof updated[]={
            {0x87e4d8,72,UINT64_C(0x89bd7b744714a9e6)}, {0x87d8b0,65,UINT64_C(0x16fc725dbcc61496)},
            {0x307bae,21,UINT64_C(0x997a5ad74cf21b1d)}, {0x307c48,23,UINT64_C(0x92cd1ffaafc94b0b)},
            {0x307d4e,15,UINT64_C(0x7df0f2349ffbc5b5)}, {0x307d99,23,UINT64_C(0x55ba0af536e67504)}};
        const auto match=[&](const auto& proof,X64ShadowFields rva)->X64ShadowFields{
            if(!image.data.contains(rva.quality,4)||!image.data.contains(rva.dirty,4)||
               !image.data.contains(rva.cvar,sizeof(uintptr_t)))return {};
            for(const auto& part:proof)if(!image.text.contains(part.rva,part.size))return {};
            if(!NorthlightX64World::verifyCode(base,proof))return {};
            return {base+rva.quality,base+rva.dirty,base+rva.cvar};
        };
        if(nt.FileHeader.TimeDateStamp==0x6b05ba65&&nt.OptionalHeader.SizeOfImage==0x1edf000)
            return match(original,{0x1926bcc,0xe22474,0x1b73450});
        if(nt.FileHeader.TimeDateStamp==0x6b0dd6ba&&nt.OptionalHeader.SizeOfImage==0x21a7000)
            return match(updated,{0x1c0d764,0x10ff8cc,0x1e58110});
        return {};
    }();
    return fields;
}
#endif
template<class Read> bool verifyCode(Read read){
    struct Proof {std::uintptr_t address;unsigned size;const char* sha;};
    const Proof proof[]={
        {0x873f80,18,"6ba473f22d8c83766c32d4ac280cf382eabc76e0bfb7bd7d00b3df4bf4b1c016"},
        {0x874210,44,"9aed82fe89b840c5f5319bf4b497815a1defdfebccbc62a0c36e8ef09dc4c2f8"},
        {0x875f80,983,"904fd1e43a4b9b4db3c44b4afe6bf0f6e7ca52bc6a4ba04de00142de4e329606"},
        {0x78e85a,50,"afe91101ea58a2f456e115fabbc3e7991c458e415510abdd34c735a6962bfb64"}};
    constexpr unsigned chunk=NorthlightStream::ClientCodeObservation::MaxSpanBytes;
    unsigned char bytes[983];
    for(const auto& p:proof){
        for(unsigned offset=0;offset<p.size;offset+=chunk)
            if(!read(p.address+offset,bytes+offset,std::min(chunk,p.size-offset)))return false;
        if(!NorthlightBlpMipGuard::digest(bytes,p.size,p.sha))return false;
    }
    return true;
}
inline bool verified(){
#ifdef NORTHLIGHT_REPLAY_STAND
    auto* context=NorthlightStream::StandInputs::currentContext();
    if(!context||context->targetBase()!=0x400000)return false;
    static thread_local std::uint64_t identity=0;
    static thread_local bool supported=false;
    if(identity!=context->identity()){
        identity=context->identity();
        supported=verifyCode([&](auto address,auto output,auto size){return context->readObservedCode(address,output,size);});
    }
    return supported;
#elif defined(_WIN64)
    return x64Fields().quality!=0;
#else
    static const bool supported=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))==0x400000&&
        verifyCode(NorthlightWorldContext::readSelfLive);
    return supported;
#endif
}
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
template<class Read> State sampleX64(Read read){
    const auto& fields=x64Fields();
    State result;
    uintptr_t cvar=0;
    constexpr uintptr_t NumericValue=0x54;
    if(!fields.quality||!read(fields.cvar,&cvar,sizeof cvar)||cvar<0x10000||cvar>UINTPTR_MAX-NumericValue-4||(cvar&7)||
       !read(cvar+NumericValue,&result.configured,sizeof result.configured)||result.configured>5||
       !read(fields.quality,&result.runtime,sizeof result.runtime)||result.runtime>5||
       !read(fields.dirty,&result.pending,sizeof result.pending)||result.pending>1)return {};
    result.readable=true;return result;
}
#endif
template<class Snapshot> State sampleRendererFrame(Snapshot* snapshot,bool streamed){
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
    if(streamed&&!snapshot)return {};
    return sampleX64(static_cast<bool(*)(uintptr_t,void*,size_t)>(NorthlightX64World::readFrame));
#else
    return sampleFrame(snapshot,streamed,NorthlightWorldContext::readSelf);
#endif
}
inline std::atomic<std::uintptr_t> owner{0};
inline std::atomic<DWORD> requestedAt{0};
inline std::atomic<bool> wanted{false};
inline Controller controller; // Only producerPresent() on the game thread accesses it.
inline void publish(const void* device,bool replace){
    const auto id=reinterpret_cast<std::uintptr_t>(device);auto current=owner.load(std::memory_order_acquire);
    if(replace&&current==0){owner.compare_exchange_strong(current,id,std::memory_order_acq_rel);current=owner.load(std::memory_order_acquire);}
    if(current!=id)return;
    requestedAt.store(GetTickCount(),std::memory_order_relaxed);wanted.store(replace,std::memory_order_release);
}
inline void release(const void* device){
    auto id=reinterpret_cast<std::uintptr_t>(device);
    if(owner.load(std::memory_order_acquire)!=id)return;
    wanted.store(false,std::memory_order_release);owner.compare_exchange_strong(id,0,std::memory_order_acq_rel);
}
inline bool replacementRequested(){
    return owner.load(std::memory_order_acquire)&&wanted.load(std::memory_order_acquire)&&
        DWORD(GetTickCount()-requestedAt.load(std::memory_order_relaxed))<1000;
}
// No callbacks or instruction patches in the client; its own dirty path frees
// and recreates the maps on a provider change. The saved CVar is never written.
inline void producerPresent(){
#if !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
    const bool replace=replacementRequested();
    if((!replace&&!controller.leased())||!verified())return;
#ifdef _WIN64
    const State state=sampleX64(static_cast<bool(*)(uintptr_t,void*,size_t)>(NorthlightX64World::read));
    const auto& fields=x64Fields();
    controller.update(state,replace,[&](std::uintptr_t slot,unsigned value){
        const auto address=slot==Quality?fields.quality:fields.dirty;
        SIZE_T written=0;
        return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof value,&written)&&written==sizeof value;
    });
#else
    const State state=sample(NorthlightBlpMipGuard::read);
    controller.update(state,replace,[](std::uintptr_t address,unsigned value){SIZE_T written=0;return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,4,&written)&&written==4;});
#endif
#endif
}
} // namespace NorthlightNativeShadowControl
