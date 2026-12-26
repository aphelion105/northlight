#pragma once
#include "../core/native_shadow_control.h"
#include "world_context_x64_image.h"
#include <cstdint>

namespace NorthlightNativeShadowControl {
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
struct X64ShadowFields {std::uintptr_t quality=0,dirty=0,cvar=0,integerField=0;};
inline X64ShadowFields x64Fields(){
    const auto& image=NorthlightX64World::verifiedImage();
    const auto base=image.world.base;
    const auto& fields=image.shadow;
    if(!base||!fields.quality||!fields.dirty||!fields.cvar||!fields.integerField)return {};
    return {base+fields.quality,base+fields.dirty,base+fields.cvar,fields.integerField};
}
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
