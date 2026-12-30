#pragma once

#include "fragment_colour_spirv.h"

// Folds Native's nlFogSpell into a stock translucent fragment shader.
//
// The stock module keeps its textures, combiners and alpha test. Its Location 0
// colour output becomes a Private shadow, and before every return of the entry
// function the shadow's rgb goes through nlFogSpell with the draw's blend mode and
// the result is stored to the real output. nlFogSpell and everything it calls come
// from SpellFogDonor (built from the shared SpellFog.glsl by build_vulkan_layer.py),
// so the fog math is never written a second time here. Any construct the rewriter
// does not know makes it return false, and the caller keeps the stock module.
namespace nlvk {
namespace spell_fog_spirv = fragment_donor_spirv;

// code/words: the stock fragment module. donor/donorWords: SpellFogDonor. blend: 2..5.
inline bool foldSpellFog(const uint32_t* code,size_t words,const uint32_t* donor,size_t donorWords,unsigned blend,
                         std::vector<uint32_t>& out){
    if(blend<2||blend>5){out.clear();return false;}
    return fragment_donor_spirv::link(code,words,donor,donorWords,"nlFogSpell(vf3;f1;",out,
        [&](auto& patch){return fragment_colour::apply(patch,blend);});
}

// Keep the stock version. SPIR-V 1.4 removed BufferBlock, while older
// clients can require SPIR-V 1.0 and cannot import the StorageBuffer donor.
template<size_t LegacyWords,size_t ModernWords>
inline bool foldSpellFogForVersion(const uint32_t* code,size_t words,const uint32_t (&legacy)[LegacyWords],
                                   const uint32_t (&modern)[ModernWords],unsigned blend,std::vector<uint32_t>& out){
    if(!code||words<5){out.clear();return false;}
    if(code[1]>=spell_fog_spirv::Spirv14)return foldSpellFog(code,words,modern,ModernWords,blend,out);
    return foldSpellFog(code,words,legacy,LegacyWords,blend,out);
}
}
