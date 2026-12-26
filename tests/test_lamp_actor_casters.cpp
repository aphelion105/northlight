#include "lamp_actor_casters.h"
#include <cassert>
#include <cstdio>
using namespace nlvk::lamp_actors;
using NorthlightGI::Vec3;

static NorthlightLocalLights::Light lamp(float x,float y,float z,float range=10){
    NorthlightLocalLights::Light l{};
    l.position[0]=x;l.position[1]=y;l.position[2]=z;l.attenuationStart=1;l.attenuationEnd=range;
    l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1;l.sourceId=7;l.kind=3;l.flags=NorthlightLocalLights::CastShadow;
    return l;
}
static const Axes Upright={1,0,0, 0,1,0, 0,0,1},Turned={0,1,0, -1,0,0, 0,0,1};   // the second faces +Y
static Casters at(std::initializer_list<Vec3> roots){
    Casters c;
    for(const auto& root:roots){c.draws.push_back({c.draws.size(),0,c.roots.size(),1});c.roots.push_back(root);c.axes.push_back(Upright);}
    return c;
}
// A placed model, not rotated, that reaches one yard around its origin.
static Placements model(Vec3 origin){
    NorthlightGI::WorldPlacementCoverage m;
    m.matrix[0]=m.matrix[4]=m.matrix[8]=1;m.translation=origin;
    m.low=Vec3(origin.x-1,origin.y-1,origin.z-1);m.high=Vec3(origin.x+1,origin.y+1,origin.z+1);
    return {m};
}
static void reaching(){
    const auto light=lamp(0,0,2);
    const auto casters=at({{6,0,0},{60,0,0}});
    const auto hit=reach(light,casters,{},256);
    assert((hit.masks[0]&1u)&&!(hit.masks[0]&2u));   // +X yes, -X no
    assert(!hit.masks[1]&&hit.score>0);
    assert(!reach(light,at({{60,0,0}}),{},256).faces);
    // The lantern the lamp belongs to is a placed model; a player next to it is not.
    const auto mixed=reach(light,at({{0,0,1},{1,0,0}}),model({0,0,1}),256);
    assert(!mixed.masks[0]&&mixed.masks[1]);
    // Counts the placed models looked at: none for a root out of reach, and none after a match.
    auto pair=model({0,0,1});pair.push_back(model({40,0,0})[0]);
    assert(mixed.placementTests==2&&reach(light,at({{0,0,1},{1,0,0},{60,0,0}}),pair,256).placementTests==3);
    Casters instanced;
    instanced.roots={{2,0,0},{0,0,1}};instanced.axes={Upright,Upright};instanced.draws={{0,0,0,2}};
    assert(reach(light,instanced,{},256).faces&&!reach(light,instanced,model({0,0,1}),256).faces);
    // Someone who stands on the origin of a rug, but faces another way than it lies, still casts.
    auto standing=at({{4,0,0}});
    assert(!reach(light,standing,model({4,0,0}),256).faces);
    standing.axes[0]=Turned;
    assert(reach(light,standing,model({4,0,0}),256).faces);
    // A placed model that is turned 30 degrees and scaled by 1.5 is still found.
    const float c=1.5f*.8660254f,s=1.5f*.5f;
    auto rotated=model({4,0,0});
    const float matrix[9]={c,-s,0, s,c,0, 0,0,1.5f};   // its columns are the model's axes
    std::copy_n(matrix,9,rotated[0].matrix);
    standing.axes[0]={c,s,0, -s,c,0, 0,0,1.5f};
    assert(!reach(light,standing,rotated,256).faces);
    standing.axes[0]={c,-s,0, s,c,0, 0,0,1.5f};   // turned the other way
    assert(reach(light,standing,rotated,256).faces);
    // A lantern may swing: whatever encloses the lamp stays out at any rotation.
    auto swinging=at({{0,0,2.5f}});
    swinging.axes[0]=Turned;
    assert(!reach(light,swinging,model({0,0,2.5f}),256).faces);
}
static void radius(){
    // The camera at the origin looks along +X and slightly down at a player 15 yards away.
    const Vec3 eye(0,0,6),forward(.95f,0,-.3122f);
    const auto kept=[&](std::initializer_list<Vec3> roots,float yards){
        auto casters=at(roots);
        limitRadius(casters,eye,forward,yards);
        std::vector<size_t> commands;
        for(const auto& draw:casters.draws)commands.push_back(draw.command);
        return commands;
    };
    using Kept=std::vector<size_t>;
    const Vec3 player(14.25f,0,0),beside(14.25f,8,0),close(3,6,0),distant(20,30,0);
    // The radius counts from the player: zooming out past it must not drop the player or whoever stands close by.
    assert((kept({player,beside,close,distant},12)==Kept{0,1,2}));
    assert((kept({distant,player},12)==Kept{1}));
    assert((kept({player,distant},0)==Kept{0,1}));
    // Someone behind the camera is not the player.
    assert(kept({Vec3(-14.25f,0,10)},12).empty());
    // The camera may look up past a player it stands close to.
    assert((kept({Vec3(2,3,2)},12)==Kept{0}));
    // One instance inside keeps the whole draw.
    Casters instanced;
    instanced.roots={distant,player};instanced.axes={Upright,Upright};instanced.draws={{0,0,0,2}};
    limitRadius(instanced,eye,forward,12);
    assert(instanced.draws.size()==1);
}
static void budget(){
    const auto make=[](unsigned slot,unsigned faces,float score){Lamp l;l.slot=slot;l.faces=faces;l.score=score;return l;};
    std::vector<Lamp> lamps={make(0,63,1),make(1,3,10),make(2,7,1.1f)};
    auto copy=lamps;
    admit(copy,{},8);
    assert(copy.size()==2&&copy[0].slot==1&&copy[1].slot==2);
    copy=lamps;
    admit(copy,{true,false,false},8);   // slot 0 drew last time, so it beats slot 2
    assert(copy.size()==2&&copy[0].slot==1&&copy[1].slot==0);
    copy=lamps;
    admit(copy,{true,false,false},7);   // never half a lamp
    assert(copy.size()==1);
    // Slot 1 refreshes on its own: slot 0 still wins the close call at its next refresh.
    std::vector<bool> drawn={true,true};
    forgetDrawn(drawn,3,std::vector<Lamp>{lamps[1]});
    assert((drawn==std::vector<bool>{true,false,false}));
}
static void projection(){
    struct {struct {float px=1.1f,py=1.96f;} projection;float inverseView[16]={0,1,0,0, 0,0,1,0, 1,0,0,0, -9000,4000,80,1};} state;
    const float world[3]={-8976.f,4005.f,79.f},light[3]={-8980.f,4003.f,82.f};
    const float relative[3]={20,3,2};
    // The view of `world`: right is +Y, up is +Z, forward is +X.
    const float view[3]={5,-1,24};
    const float clip[4]={view[0]*state.projection.px,-view[1]*state.projection.py,view[2],1};
    for(unsigned face=0;face<6;++face){
        float want[16],matrix[4][4];
        assert(NorthlightPointShadow::faceMatrix(light,.1f,13,face,want,256));
        assert(faceFromClip(state,relative,13,face,256,matrix));
        for(unsigned row=0;row<4;++row){
            double expected=want[12+row],got=0;
            for(unsigned k=0;k<3;++k)expected+=double(world[k])*want[4*k+row];
            for(unsigned k=0;k<4;++k)got+=double(clip[k])*matrix[k][row];
            assert(std::fabs(expected-got)<.01);
        }
    }
}
int main(){reaching();radius();budget();projection();std::puts("PASS lamp actor casters: reach, placed models, radius, face budget, projection");}
