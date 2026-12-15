#pragma once
// Stock client weather art identity and the D3D9 rain blend rule, shared by the D3D11 and Vulkan backends.
// Pure: no graphics API headers.
#include <cstdint>

namespace NorthlightStockWeather {
inline bool stockRainArt(std::uint64_t hash,unsigned format,unsigned w,unsigned h) {
    // Stock RainDrop01 and RainDropRed01, including resources uploaded as decoded BGRA.
    if (h!=8*w || (w!=4 && w!=8 && w!=16)) return false;
    const unsigned level=w==4?0:w==8?1:2;
    constexpr std::uint64_t regular[]={0x48bddb4cc6574852ull,0x3110f4fbdde8a992ull,0xde9331cb560b9814ull};
    constexpr std::uint64_t red[]={0x8bbcc42d819207cfull,0xa37a1f1f74751c49ull,0xfe621c73366e6ffcull};
    constexpr std::uint64_t regularBGRA[]={0x541215fa767d1df9ull,0xc9bd4d293015abe6ull,0x781f523102d1de69ull};
    constexpr std::uint64_t redBGRA[]={0x4242cd30979b5bafull,0xf9dbbbc4dec9146bull,0x6301d69b671bcac4ull};
    return (format==0x33545844 && hash==regular[level]) || (format==0x35545844 && hash==red[level]) ||
           (format==21 && (hash==regularBGRA[level] || hash==redBGRA[level]));
}
inline bool stockSnowArt(std::uint64_t hash,unsigned format,unsigned w,unsigned h) {
    if (w!=h || (w!=16 && w!=32 && w!=64)) return false;
    const unsigned level=w==16?0:w==32?1:2;
    constexpr std::uint64_t compressed[]={0x6298e6913bd39d70ull,0xd2b3bd323266bc3aull,0x50aa504baa78b237ull};
    constexpr std::uint64_t bgra[]={0x788f508773077658ull,0x069cffc0f345604eull,0x82892601493d1ba5ull};
    return (format==0x33545844 && hash==compressed[level]) || (format==21 && hash==bgra[level]);
}
inline bool rainMist(std::uint64_t hash,unsigned format,unsigned w,unsigned h,bool raining,bool backdrop) {
    if (backdrop || !raining || format!=21 || h!=4*w) return false;
    // Logical BGRA mips shared by the client art's WeatherMistGrainy01 and SnowMist01.
    // The texture reader selects the first mip <= 32 pixels, or its last available mip.
    return (w==8 && hash==0x404641c553044cfcull) || (w==16 && hash==0x0a699dcbe5f63de8ull) ||
           (w==32 && hash==0xf4e11d9b490f58f3ull);
}

enum class Factor { DestColor, SrcColor, SrcAlpha, InvSrcAlpha, DestAlpha, Other };
enum class Op { Add, Other };
struct Blend { Factor src, dst; Op op; Factor srcAlpha, dstAlpha; Op opAlpha; };
// D3D9 rain ties alpha to the colour factors unless the material enables separate alpha blending.
// Returns false (out untouched) when the draw is not the stock rain blend.
inline bool rainBlend(const Blend& in,Blend& out) {
    if (in.op!=Op::Add || in.src!=Factor::DestColor || in.dst!=Factor::SrcColor) return false;
    out=in;
    out.src=Factor::SrcAlpha;out.dst=Factor::InvSrcAlpha;
    if (in.opAlpha==Op::Add && in.srcAlpha==Factor::DestAlpha && in.dstAlpha==Factor::SrcAlpha) {
        out.srcAlpha=Factor::SrcAlpha;out.dstAlpha=Factor::InvSrcAlpha;
    }
    return true;
}
}
