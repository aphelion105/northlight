#pragma once
#include "../core/native_shadow_control.h"
#include "world_context_x64_image.h"
#include <cstdint>

#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
#include "client_builds_x64.h"
#endif

namespace NorthlightNativeShadowControl {
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
struct X64ShadowFields {std::uintptr_t quality=0,dirty=0,cvar=0,integerField=0;};
/// Returns the native x64 shadow fields for the running client build.
/// 
/// Resolves and caches the addresses of:
/// - `quality`: the client's extShadowQuality value.
/// - `dirty`: the shadow state dirty flag.
/// - `cvar`: the cvar numeric-value storage used for the configured quality.
/// 
/// The resolver verifies the executable image and looks up the build-specific
/// RVAs and code proofs in northlight-client-builds.json. It validates that
/// those addresses and code signatures lie inside the expected image regions.
/// Returns zero-filled fields when the build is unsupported or verification fails.
inline const X64ShadowFields& x64Fields(){
    static const X64ShadowFields fields=[]()->X64ShadowFields{
        const auto& image=NorthlightX64World::verifiedImage();
        const auto base=image.world.base;
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if(!base||!NorthlightX64World::read(base,dos)||!NorthlightX64World::read(base+dos.e_lfanew,nt))return {};
        // extShadowQuality registration, mode setter, dirty processing and
        // the producer's level-zero exit. The newer build inlines map cleanup.
        const auto match=[&](const auto& proof,X64ShadowFields rva)->X64ShadowFields{
            if(!image.data.contains(rva.quality,4)||!image.data.contains(rva.dirty,4)||
               !image.data.contains(rva.cvar,sizeof(uintptr_t)))return {};
            for(const auto& part:proof)if(!image.text.contains(part.rva,part.size))return {};
            if(!NorthlightX64World::verifyCode(base,proof))return {};

            return {base+rva.quality,base+rva.dirty,base+rva.cvar,0x54};
        };
        // A build listed in the JSON beside this module is identified by the SHA-256 of its executable.
        if(const auto* listed=NorthlightClientBuilds::currentBuild()){
            const auto fields=match(listed->shadow.proofs,{listed->shadow.quality,listed->shadow.dirty,listed->shadow.cvar});
            if(fields.quality)return fields;
        }
        return {};
    }();
    return fields;
}
#endif
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
// Vulkan uses its catalog by default. D3D9 supplies the verified registration and setter fields.
template<class Read> State sampleX64(Read read,const X64ShadowFields& fields=x64Fields()){
    State result;
    uintptr_t cvar=0;
    const auto numericValue=fields.integerField;
    if(!numericValue||!fields.quality||!read(fields.cvar,&cvar,sizeof cvar)||cvar<0x10000||cvar>UINTPTR_MAX-numericValue-4||(cvar&7)||
       !read(cvar+numericValue,&result.configured,sizeof result.configured)||result.configured>5||
       !read(fields.quality,&result.runtime,sizeof result.runtime)||result.runtime>5||
       !read(fields.dirty,&result.pending,sizeof result.pending)||result.pending>1)return {};
    result.readable=true;return result;
}
#endif
} // namespace NorthlightNativeShadowControl
