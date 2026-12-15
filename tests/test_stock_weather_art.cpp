#include "stock_weather_art.h"
#include <cassert>
#include <cstdio>

using namespace NorthlightStockWeather;
static bool same(const Blend& a,const Blend& b){
    return a.src==b.src&&a.dst==b.dst&&a.op==b.op&&a.srcAlpha==b.srcAlpha&&a.dstAlpha==b.dstAlpha&&a.opAlpha==b.opAlpha;
}
int main(){
    assert(stockRainArt(0x48bddb4cc6574852ull,0x33545844,4,32)&&stockRainArt(0x4242cd30979b5bafull,21,4,32));
    assert(stockRainArt(0xfe621c73366e6ffcull,0x35545844,16,128));
    assert(!stockRainArt(0x48bddb4cc6574853ull,0x33545844,4,32));
    assert(!stockRainArt(0x48bddb4cc6574852ull,0x33545844,8,64));
    assert(!stockRainArt(0x48bddb4cc6574852ull,0x35545844,4,32));
    assert(stockSnowArt(0xd2b3bd323266bc3aull,0x33545844,32,32)&&stockSnowArt(0x069cffc0f345604eull,21,32,32));
    assert(!stockSnowArt(0xd2b3bd323266bc3bull,0x33545844,32,32));
    assert(!stockSnowArt(0xd2b3bd323266bc3aull,0x33545844,32,16));
    assert(rainMist(0x404641c553044cfcull,21,8,32,true,false));
    assert(!rainMist(0x404641c553044cfdull,21,8,32,true,false));
    assert(!rainMist(0x404641c553044cfcull,21,32,8,true,false));
    assert(!rainMist(0x404641c553044cfcull,21,8,32,true,true));   // menu backdrop keeps its mist
    assert(!rainMist(0x404641c553044cfcull,21,8,32,false,false));  // snow keeps the same art

    const Blend stock{Factor::DestColor,Factor::SrcColor,Op::Add,Factor::Other,Factor::Other,Op::Add};
    Blend out{};
    // Colour rewritten, an uncoupled alpha pair is kept.
    assert(rainBlend(stock,out));
    assert(same(out,{Factor::SrcAlpha,Factor::InvSrcAlpha,Op::Add,Factor::Other,Factor::Other,Op::Add}));
    // Coupled alpha follows the colour rewrite.
    Blend coupled=stock;coupled.srcAlpha=Factor::DestAlpha;coupled.dstAlpha=Factor::SrcAlpha;
    assert(rainBlend(coupled,out));
    assert(same(out,{Factor::SrcAlpha,Factor::InvSrcAlpha,Op::Add,Factor::SrcAlpha,Factor::InvSrcAlpha,Op::Add}));
    // Coupled factors under another alpha op stay as authored.
    Blend other=coupled;other.opAlpha=Op::Other;
    assert(rainBlend(other,out)&&out.srcAlpha==Factor::DestAlpha&&out.dstAlpha==Factor::SrcAlpha&&out.opAlpha==Op::Other);
    // Anything else is left alone, and out is untouched.
    const Blend before=out;
    Blend bad=stock;bad.op=Op::Other;
    assert(!rainBlend(bad,out)&&same(out,before));
    bad=stock;bad.src=Factor::SrcAlpha;assert(!rainBlend(bad,out));
    bad=stock;bad.dst=Factor::InvSrcAlpha;assert(!rainBlend(bad,out));
    std::puts("stock weather art ok");
    return 0;
}
