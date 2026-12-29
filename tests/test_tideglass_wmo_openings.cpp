// A building's interior is left out of distant reflections unless a wide
// portal opens it to the outside. Daggercap Cave (Howling Fjord) is an
// indoor-only group behind cave mouths of 12000-24000 square yards; the
// Vrykul houses around it have doors of 30-60. Synthetic roots below
// follow those shapes.
#include "world/world_wmo.h"
#include "world/world_placement.h"
#include "world/world_scene.h"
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
    for(auto error:{ArchiveError::Missing,ArchiveError::Budget,ArchiveError::Changed,
                    ArchiveError::Cancelled,ArchiveError::Io,ArchiveError::Unsupported})
    for(bool streaming:{false,true})for(bool promoted:{false,true}){
        SceneResult result;
        result.error=SceneError::Archive;
        result.archiveError=error;
        result.asset="missing.blp";
        const bool deferred=streaming&&!promoted&&error==ArchiveError::Missing;
        assert(result.DeferMissingTexture(streaming,promoted)==deferred);
        assert(result.error==(deferred?SceneError::None:SceneError::Archive));
        assert(result.archiveError==(deferred?ArchiveError::None:error));
        assert(result.asset.empty()==deferred);
    }
    // Two pairs of ADT border records from Felwood. Both rotations refer to
    // the same transform. Real movement must still reject the duplicate.
    for(float rotation:{-123.358642578125f,26.613677978515625f}){
        PlacementPose a{},b{};
        a.rotation[1]=rotation;b.rotation[1]=rotation+360.f;
        assert(SamePlacement(a,b)&&SamePlacement(b,a));
        a.rotation[1]=std::nextafter(rotation,0.f);
        assert(!SamePlacement(a,b));
        a.rotation[1]=rotation;
        ++a.scale;assert(!SamePlacement(a,b));--a.scale;
        a.position[0]=1;assert(!SamePlacement(a,b));
    }
    constexpr uint32_t Indoor=0x2000,Outdoor=0x8;
    {
        // A group with a large shared palette only owns its drawable materials.
        // Preserve draw order, reuse repeated IDs and skip transparent batches.
        std::vector<uint8_t> header,group(68),file,normals,batches(4*24);
        Put32(header,17);Chunk(file,"MVER",header);
        group[9]=Indoor>>8;
        Chunk(group,"MOPY",std::vector<uint8_t>(2));
        Chunk(group,"MOVI",{0,0,1,0,2,0});
        Chunk(group,"MOVT",std::vector<uint8_t>(36));
        for(int i=0;i<3;++i){PutF(normals,0);PutF(normals,0);PutF(normals,1);}
        Chunk(group,"MONR",normals);
        Chunk(group,"MOTV",std::vector<uint8_t>(24));
        for(int i=0;i<4;++i){batches[i*24+16]=3;batches[i*24+20]=2;}
        batches[23]=255;batches[47]=4;batches[71]=255;batches[95]=9;
        Chunk(group,"MOBA",batches);Chunk(group,"MODR",{3,0});
        Chunk(file,"MOGP",group);
        WmoGroupView view({file.data(),file.size()});
        WmoRoot root;root.materials.resize(256);
        root.materials[255].texture.name="wall.blp";root.materials[255].nightEmission=77;
        root.materials[4].blend=2;
        root.materials[9].texture.name="door.blp";root.materials[9].blend=1;
        WmoLiquid liquid;std::vector<uint16_t> references;StaticModel mesh;
        assert(view.OnlyIndoors() && view.Liquid(liquid)==WmoError::None && !liquid.width);
        assert(view.References(4,8,references)==WmoError::None && references==std::vector<uint16_t>{3});
        assert(view.Geometry(root,4096,mesh)==WmoError::None);
        assert(mesh.textures.size()==2 && mesh.textures[0].name=="wall.blp" && mesh.textures[1].name=="door.blp");
        assert(mesh.draws.size()==3 && mesh.draws[0].texture==0 && mesh.draws[1].texture==0 && mesh.draws[2].texture==1);
        assert(mesh.draws[0].nightEmission==77 && mesh.draws[2].blend==1);
    }
    {
        // A converted dry building can have stale outer length metadata.
        // The contained chunks must still end exactly at the physical EOF.
        std::vector<uint8_t> header,group(68),file;
        Put32(header,17);
        Chunk(file,"MVER",header);
        group[9]=Indoor>>8;
        Chunk(group,"MOPY",std::vector<uint8_t>(2));
        Chunk(group,"MOVI",std::vector<uint8_t>(6));
        Chunk(group,"MOVT",std::vector<uint8_t>(36));
        Chunk(group,"MONR",std::vector<uint8_t>(36));
        Chunk(group,"MOTV",std::vector<uint8_t>(24));
        Chunk(group,"MOBA",std::vector<uint8_t>(24));
        auto decode=[&](unsigned extra,unsigned truncate=0){
            file.resize(12);
            Chunk(file,"MOGP",group);
            const auto length=uint32_t(group.size()+extra);
            for(unsigned i=0;i<4;++i)file[16+i]=uint8_t(length>>(i*8));
            file.resize(file.size()-truncate);
            WmoLiquid liquid;
            return DecodeWmoLiquid({file.data(),file.size()},liquid);
        };
        assert(decode(96)==WmoError::None);
        assert(WmoGroupOnlyIndoors({file.data(),file.size()}));
        assert(decode(128)==WmoError::None);
        assert(decode(1)==WmoError::Layout);
        assert(decode(160)==WmoError::Layout);
        assert(decode(95,1)==WmoError::Layout);
        group[9]|=0x10;
        assert(decode(96)==WmoError::Layout);
        group[9]=Indoor>>8;
        group[52]=1;
        assert(decode(96)==WmoError::Layout);
        group[52]=0;
        Chunk(group,"MLIQ",std::vector<uint8_t>(30));
        assert(decode(96)==WmoError::Layout);
    }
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
