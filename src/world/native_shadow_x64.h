#pragma once
#include "../core/native_shadow_control.h"
#include "world_context_x64_image.h"
#include <cstdint>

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
} // namespace NorthlightNativeShadowControl
