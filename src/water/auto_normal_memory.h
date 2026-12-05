#pragma once
#include <cstdint>

namespace NorthlightAutoNormalMemory {
inline std::uint64_t budget(std::uint64_t available,std::uint64_t current,std::uint64_t textureAvailable=0){
    // Leave the world's 768 MiB build floor plus room for native streaming.
    // Separate recovery keeps the cache from growing back into the same stall.
    if(available<(896ull<<20))return 32ull<<20;
#ifdef _WIN64
    // Rotating through Ratchet's material set repeatedly evicted maps at 96 MiB.
    constexpr auto warmBudget=192ull<<20;
#else
    constexpr auto warmBudget=96ull<<20;
#endif
    // A rotating crowd can touch over 200 MiB of maps. Only grow into the
    // larger tier with headroom in both the process and the graphics driver.
    // Separate thresholds avoid repeated eviction near the boundary.
    constexpr auto crowdBudget=256ull<<20;
    if(available>=(1536ull<<20)&&textureAvailable>=(768ull<<20))return crowdBudget;
    if(current==crowdBudget&&available>=(1152ull<<20)&&textureAvailable>=(512ull<<20))return crowdBudget;
    constexpr auto middleBudget=192ull<<20;
    if(current>warmBudget&&available>=(1024ull<<20)&&textureAvailable>=(384ull<<20))return middleBudget;
    return available>=(1024ull<<20)||current>warmBudget?warmBudget:current;
}
inline std::uint64_t mipBytes(D3DFORMAT format,unsigned width,unsigned height,unsigned levels){
    unsigned block=0,texel=16;
    switch(format){
    case D3DFMT_DXT1:block=8;break;
    case D3DFMT_DXT2:case D3DFMT_DXT3:case D3DFMT_DXT4:case D3DFMT_DXT5:block=16;break;
    case D3DFMT_A8:case D3DFMT_L8:case D3DFMT_P8:texel=1;break;
    case D3DFMT_R5G6B5:case D3DFMT_X1R5G5B5:case D3DFMT_A1R5G5B5:case D3DFMT_A4R4G4B4:case D3DFMT_A8L8:case D3DFMT_V8U8:case D3DFMT_L16:texel=2;break;
    case D3DFMT_R8G8B8:texel=3;break;
    case D3DFMT_A8R8G8B8:case D3DFMT_X8R8G8B8:case D3DFMT_A8B8G8R8:case D3DFMT_X8B8G8R8:case D3DFMT_G16R16:case D3DFMT_R32F:texel=4;break;
    case D3DFMT_A16B16G16R16:case D3DFMT_A16B16G16R16F:case D3DFMT_G32R32F:texel=8;break;
    default:break; // Unknown static formats retain a conservative 128-bit estimate.
    }
    if(!width||!height)return 0;
    // Exact geometric series, including explicit partial chains and DXT's
    // minimum one-block tail at 2x2 and 1x1.
    if(width==height&&width<=16384&&(width&(width-1))==0){
        const unsigned full=unsigned(__builtin_ctz(width))+1;
        const unsigned count=levels&&levels<full?levels:full;
        if(!block){const std::uint64_t last=width>>(count-1);return (std::uint64_t(width)*width*4-last*last)/3*texel;}
        if(width<4)return std::uint64_t(block)*count;
        const unsigned geometric=count<full-2?count:full-2;
        const std::uint64_t edge=width>>2,last=edge>>(geometric-1);
        return ((edge*edge*4-last*last)/3+count-geometric)*block;
    }
    std::uint64_t bytes=0;unsigned level=0;
    do{
        bytes+=block?((std::uint64_t(width)+3)/4)*((std::uint64_t(height)+3)/4)*block:std::uint64_t(width)*height*texel;
        if((levels&&++level>=levels)||(width==1&&height==1))break;
        width=width>1?width/2:1;height=height>1?height/2:1;
    }while(true);
    return bytes;
}
}
