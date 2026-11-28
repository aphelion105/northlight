// A building's interior is left out of distant reflections unless a wide
// portal opens it to the outside. Daggercap Cave (Howling Fjord) is an
// indoor-only group behind cave mouths of 12000-24000 square yards; the
// Vrykul houses around it have doors of 30-60. Synthetic roots below
// follow those shapes.
#include "world/world_wmo.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace water::world;

namespace {
struct Portal { std::vector<std::array<float,3>> vertices; std::vector<std::pair<uint16_t,int16_t>> sides; };

void Put32(std::vector<uint8_t>& b,uint32_t v){for(int i=0;i<4;++i)b.push_back(uint8_t(v>>(8*i)));}
void Put16(std::vector<uint8_t>& b,uint16_t v){b.push_back(uint8_t(v));b.push_back(uint8_t(v>>8));}
void PutF(std::vector<uint8_t>& b,float f){uint32_t v;std::memcpy(&v,&f,4);Put32(b,v);}
void Chunk(std::vector<uint8_t>& out,const char* tag,const std::vector<uint8_t>& body)
{
    for(int i=3;i>=0;--i)out.push_back(uint8_t(tag[i]));
    Put32(out,uint32_t(body.size()));out.insert(out.end(),body.begin(),body.end());
}

std::vector<uint8_t> Root(const std::vector<uint32_t>& groupFlags,const std::vector<Portal>& portals,bool badIndex=false)
{
    std::vector<uint8_t> out,b;
    b.clear();Put32(b,17);Chunk(out,"MVER",b);
    b.assign(64,0);b[0]=1;b[4]=uint8_t(groupFlags.size());Chunk(out,"MOHD",b);
    b.clear();for(char c:std::string("a.blp"))b.push_back(uint8_t(c));b.resize(8,0);Chunk(out,"MOTX",b);
    b.assign(64,0);Chunk(out,"MOMT",b);
    b.clear();for(auto f:groupFlags){Put32(b,f);for(int i=0;i<6;++i)PutF(b,0);Put32(b,0xffffffffu);}Chunk(out,"MOGI",b);
    std::vector<uint8_t> pv,pt,pr;uint16_t first=0;
    for(uint16_t p=0;p<portals.size();++p){
        Put16(pt,first);Put16(pt,uint16_t(portals[p].vertices.size()+(badIndex?100:0)));for(int i=0;i<4;++i)PutF(pt,0);
        for(const auto& v:portals[p].vertices)for(float c:v)PutF(pv,c);
        first=uint16_t(first+portals[p].vertices.size());
        for(const auto& side:portals[p].sides){Put16(pr,p);Put16(pr,side.first);Put16(pr,uint16_t(side.second));Put16(pr,0);}
    }
    Chunk(out,"MOPV",pv);Chunk(out,"MOPT",pt);Chunk(out,"MOPR",pr);
    return out;
}
Portal Square(float side,uint16_t a,uint16_t b)
{return {{{0,0,0},{side,0,0},{side,0,side},{0,0,side}},{{a,1},{b,-1}}};}

WmoRoot Decode(const std::vector<uint8_t>& bytes)
{
    WmoRoot root;
    const auto error=DecodeWmoRoot({bytes.data(),bytes.size()},1<<20,root);
    assert(error==WmoError::None);
    assert(root.outdoorOpenings.size()==root.groups);
    return root;
}
}

int main()
{
    constexpr uint32_t Indoor=0x2000,Outdoor=0x8;
    {
        // Cave: indoor interior behind two wide mouths, each into its own outdoor group.
        const auto root=Decode(Root({Indoor,Outdoor,Outdoor},{Square(155,1,0),Square(109,2,0)}));
        assert(std::fabs(root.outdoorOpenings[0]-155)<.01f);
        assert(root.outdoorOpenings[1]==0 && root.outdoorOpenings[2]==0);
        assert(WmoGroupSeenFromAfar(root,0));
    }
    {
        // House: a 6 x 6 yard door. Its room stays out of distant reflections.
        const auto root=Decode(Root({Outdoor,Indoor},{Square(6,1,0)}));
        assert(std::fabs(root.outdoorOpenings[1]-6)<.01f);
        assert(!WmoGroupSeenFromAfar(root,1));
    }
    {
        // A wide arch between two rooms does not open either to the outside.
        const auto root=Decode(Root({Indoor,Indoor,Outdoor},{Square(100,0,1),Square(2,1,2)}));
        assert(root.outdoorOpenings[0]==0);
        assert(std::fabs(root.outdoorOpenings[1]-2)<.01f);
        assert(!WmoGroupSeenFromAfar(root,0));
    }
    {
        // Malformed portal tables are optional evidence: the root still decodes, nothing is opened.
        const auto root=Decode(Root({Indoor,Outdoor},{Square(155,1,0)},true));
        assert(root.outdoorOpenings[0]==0 && !WmoGroupSeenFromAfar(root,0));
    }
    {
        // No portals at all, and a group index beyond the root.
        const auto root=Decode(Root({Indoor},{}));
        assert(!WmoGroupSeenFromAfar(root,0) && !WmoGroupSeenFromAfar(root,7));
    }
    std::puts("tideglass WMO openings ok");
}
