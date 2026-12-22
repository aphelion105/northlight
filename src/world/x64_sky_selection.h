#pragma once
#include "world_context_x64_layout.h"
#include "sky_lighting_decode.h"

// Select the native sky layers from a verified AMD64 lighting block. None of
// the layer pointers are dereferenced. The draw reader still proves each mesh.
namespace NorthlightX64World {
struct SkySelectionLayout {
    uintptr_t primary=0,weight=0,layers=0,weights=0,flags=0;
    bool valid() const {
        return primary>SkyWeatherIntensity&&flags<=SkyDirection-12&&
            !(primary&7)&&!(layers&7)&&!(weight&3)&&!(weights&3)&&!(flags&3)&&
            primary<weight&&weight<layers&&layers<weights&&weights<flags&&
            weight-primary>=8&&weights-layers>=24&&flags-weights>=12;
    }
};

// The planet visibility check tests the primary sky and each of three blend
// layers against the same opacity threshold. The initializer clears those
// pointers, weights and flags together, sometimes using paired 32-bit stores.
template<class Function>
SkySelectionLayout resolveSkySelection(CodeView code,CodeView ro,uintptr_t sky,const Function& function){
    if(!sky)return {};
    const auto test=code.unique("\x48\x8b\x0d????\xb3\x01\xf3\x0f\x10\x35????\x48\x85\xc9\x74\x2a"
        "\x48\x8b\x49\x30\x48\x85\xc9\x74\x21\x45\x33\xc0\x33\xd2\xe8????\x85\xc0\x74\x13"
        "\xf3\x0f\x10\x05????\x33\xc0\x0f\x2f\xc6\x0f\xb6\xdb\x0f\x47\xd8");
    const auto reset=code.unique("\xc7\x05????\xff\xff\xff\xff\x48\x89?????\x48\x89?????\x48\x89?????"
        "\x48\x89?????\x48\x89?????\x48\x89?????\x89?????\x89?????");
    if(!test||!reset||!function(test).contains(test,245)||!function(reset).contains(reset,64))return {};
    const auto threshold=code.rip(test+9,4,8),ready=code.follow(test+36);
    if(!ImageRange{ro.rva,ro.bytes.size()}.contains(threshold,4)||
       operand<float>(ro.bytes,threshold-ro.rva)!=.99f||!ImageRange{code.rva,code.bytes.size()}.contains(ready,1))return {};
    const auto write=reset+10;
    const auto reg=uint8_t(code.bytes[write+2-code.rva]);
    if(reg!=0x35&&reg!=0x1d)return {};
    const unsigned before=reg==0x35?36:35;
    if(write<before||!function(reset).contains(write-before,6)||!code.matches(write-before,"\x89?????")||
       uint8_t(code.bytes[write-before+1-code.rva])!=reg)return {};
    for(unsigned i=0;i<6;++i)if(uint8_t(code.bytes[write+7*i+2-code.rva])!=reg)return {};
    for(unsigned i=0;i<2;++i)if(uint8_t(code.bytes[write+42+6*i+1-code.rva])!=reg)return {};
    const auto primary=code.rip(test,3,7),weight=code.rip(test+45,4,8);
    const auto layers=code.rip(write+7,3,7),weights=code.rip(write+14,3,7),flags=code.rip(write+21,3,7);
    const SkySelectionLayout layout{primary-sky,weight-sky,layers-sky,weights-sky,flags-sky};
    if(!layout.valid()||code.rip(reset,2,10)+8!=primary||code.rip(write,3,7)!=primary||
       code.rip(write-before,2,6)!=weight||code.rip(write+28,3,7)!=layers+8||code.rip(write+35,3,7)!=layers+16||
       code.rip(write+42,2,6)!=weights+8||code.rip(write+48,2,6)!=flags+8)return {};
    for(unsigned i=0;i<3;++i){
        const auto at=test+64+62*i;
        if(!code.matches(at,"\x48\x8b\x05????\x48\x85\xc0\x74?\x48\x8b\x48\x30\x48\x85\xc9\x74?"
            "\x45\x33\xc0\x33\xd2\xe8????\x85\xc0\x74?\xf3\x0f\x10\x05????\x0f\x2f\xc6\x76?")||
           code.follow(at+26)!=ready||code.rip(at,3,7)!=layers+8*i||code.rip(at+35,4,8)!=weights+4*i)return {};
        if(i<2){
            if(!code.matches(at+48,"\x33\xc0\x0f\xb6\xdb\x39\x05????\x0f\x44\xd8")||
               code.rip(at+53,2,6)!=flags+4*i)return {};
        }else if(!code.matches(at+48,"\x83\x3d????\x00\x74?")||code.rip(at+48,2,7)!=flags+8)return {};
    }
    return layout;
}

struct SkySelection {float dayFraction=0;uint64_t identity=0;};

inline bool decodeSkySelection(const unsigned char (&bytes)[SkySize],const SkySelectionLayout& fields,
                               const float* camera,SkySelection& out){
    NorthlightWmoContext::Lighting light;
    if(!fields.valid()||!NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,camera,
        SkyDirection,SkyDirect,SkyAmbient,light))return false;
    const std::string_view view{reinterpret_cast<const char*>(bytes),sizeof bytes};
    // Keep both halves of each active pointer. Changing blend opacity alone
    // must not discard an otherwise current asynchronous lighting result.
    uint64_t hash=UINT64_C(14695981039346656037);
    const auto mix=[&](uint32_t value){hash=(hash^value)*UINT64_C(1099511628211);};
    bool visible=false;
    for(unsigned i=0;i<4;++i){
        auto pointer=operand<uint64_t>(view,i?fields.layers+8*(i-1):fields.primary);
        const auto weight=operand<float>(view,i?fields.weights+4*(i-1):fields.weight);
        if(!std::isfinite(weight)||weight<0||weight>1.0001f||
           (pointer&&(pointer<0x10000||pointer>UINT64_C(0x7fffffffffff)||(pointer&7))))return false;
        if(!weight)pointer=0;
        visible|=pointer!=0;
        mix(uint32_t(pointer));mix(uint32_t(pointer>>32));
        if(i)mix(operand<uint32_t>(view,fields.flags+4*(i-1)));
    }
    if(!visible||!hash)return false;
    out={light.dayFraction,hash};
    return true;
}
} // namespace NorthlightX64World
