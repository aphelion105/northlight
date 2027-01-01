#include "lamp_actor_casters.h"
#include "lamp_draw_group.h"
#include "lamp_kept_faces.h"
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

    // Consecutive parts of the same pose share the projection and placement
    // result. Preserve every draw and re-evaluate even small pose changes.
    Casters crowd;
    auto models=model({4,0,0});
    for(unsigned i=1;i<64;++i)models.push_back(model({40.f+i,0,0})[0]);
    for(unsigned actor=0;actor<128;++actor)for(unsigned part=0;part<12;++part){
        const auto n=crowd.roots.size();
        crowd.draws.push_back({n,0,n,1});
        crowd.roots.push_back({4.f,float(actor)*.025f,0});
        crowd.axes.push_back(Turned);
    }
    const auto full=reach(light,crowd,models,256);
    assert(full.masks.size()==128*12);
    for(unsigned i=0;i<128;++i){
        auto one=at({crowd.roots[12*i]});one.axes[0]=Turned;
        const auto ref=reach(light,one,models,256);
        for(unsigned j=0;j<12;++j)assert(full.masks[12*i+j]==ref.masks[0]&&ref.faces);
    }
    std::fprintf(stderr,"LAMP_BODY draws=%zu placementTests=%zu\n",full.masks.size(),full.placementTests);
    assert(full.placementTests==128*64);
    auto boundary=at({{4,0,0},{4,0,0},{4,0,0},{4.25f,0,0},{4.251f,0,0}});
    boundary.axes[1]=Turned;
    const auto separate=reach(light,boundary,models,256);
    assert(!separate.masks[0]&&separate.masks[1]&&!separate.masks[2]&&!separate.masks[3]&&separate.masks[4]);
}
struct Lit {NorthlightLocalLights::Light light;};
static void radius(){
    // The camera at the origin looks along +X and slightly down at a player 15 yards away.
    const Vec3 eye(0,0,6),forward(.95f,0,-.3122f);
    const auto kept=[&](std::initializer_list<Vec3> roots,float yards){
        auto casters=at(roots);
        limitRadius(casters,eye,forward,yards,std::vector<Lit>{});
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
    limitRadius(instanced,eye,forward,12,std::vector<Lit>{});
    assert(instanced.draws.size()==1);
}
static void carriers(){
    using Kept=std::vector<size_t>;
    const Vec3 eye(0,0,6),forward(.95f,0,-.3122f);
    auto torch=lamp(20,30,2),lantern=lamp(40,30,2);
    torch.flags|=NorthlightLocalLights::Attached;
    // The torch is in the first one's hand. The second stands next to them, the third beside a fixed lamp.
    const auto kept=[&](const std::vector<Lit>& lamps){
        auto casters=at({{20.8f,30,0},{24,30,0},{40.8f,30,0}});
        limitRadius(casters,eye,forward,12,lamps);
        Kept commands;
        for(const auto& draw:casters.draws)commands.push_back(draw.command);
        return commands;
    };
    assert((kept({{torch},{lantern}})==Kept{0}));
    assert(kept({{lantern}}).empty()&&kept({}).empty());
}
static std::vector<size_t> inRange(Casters casters,const std::vector<Lit>& lamps){
    dropUnreachable(casters,lamps);
    std::vector<size_t> commands;
    for(const auto& draw:casters.draws)commands.push_back(draw.command);
    return commands;
}
// Every lamp must see the same faces, score and placed models with and without the draws that were dropped.
static size_t sameReach(const Casters& all,const std::vector<Lit>& lamps,const Placements& models){
    auto kept=all;
    dropUnreachable(kept,lamps);
    for(const auto& lit:lamps){
        const auto want=reach(lit.light,all,models,256),got=reach(lit.light,kept,models,256);
        assert(want.faces==got.faces&&want.score==got.score&&want.placementTests==got.placementTests);
        size_t next=0;
        for(size_t i=0;i<all.draws.size();++i){
            const bool here=next<kept.draws.size()&&kept.draws[next].command==all.draws[i].command;
            assert(here?want.masks[i]==got.masks[next]:!want.masks[i]);
            next+=here;
        }
        assert(next==kept.draws.size());
    }
    return all.draws.size()-kept.draws.size();
}
static void unreachable(){
    using Kept=std::vector<size_t>;
    const std::vector<Lit> one={{lamp(0,0,0)}},two={{lamp(0,0,0)},{lamp(100,0,0)}};
    // The body box starts 2.5 yards before the root and the range of 10 yards has a 1% margin: 12.6 in all.
    assert((inRange(at({{12.59f,0,0},{12.61f,0,0},{-12.59f,0,0},{0,-12.61f,0}}),one)==Kept{0,2}));
    assert((inRange(at({{0,0,11.59f},{0,0,11.61f},{0,0,-15.09f},{0,0,-15.11f}}),one)==Kept{0,2}));
    assert((inRange(at({{100,5,0},{50,0,0},{0,5,0}}),two)==Kept{0,2}));
    assert(inRange(at({{0,0,0}}),{}).empty());
    // Draws that share a root share the answer.
    assert((inRange(at({{50,0,0},{50,0,0},{1,0,0},{1,0,0},{50,0,0}}),one)==Kept{2,3}));
    // An unknown position is not a reason to drop a draw.
    const float unknown=std::numeric_limits<float>::quiet_NaN();
    assert((inRange(at({{unknown,0,0}}),one)==Kept{0}));
    // One instance in range keeps the whole draw, and a placed one in range still keeps the whole draw out.
    Casters instanced;
    instanced.roots={{60,0,0},{2,0,0},{70,0,0},{60,0,0}};instanced.axes={Upright,Upright,Upright,Upright};
    instanced.draws={{0,0,0,2},{1,0,2,2}};
    assert((inRange(instanced,one)==Kept{0}));
    assert(sameReach(instanced,one,{})==1&&sameReach(instanced,one,model({2,0,0}))==1&&sameReach(instanced,one,model({60,0,0}))==1);
    assert(!reach(one[0].light,instanced,model({2,0,0}),256).faces&&reach(one[0].light,instanced,model({60,0,0}),256).faces);
    // Zoomed out, the watched player is kept by the radius limit and then by the lamp beside them.
    auto watched=at({{14.25f,0,0},{14.25f,8,0},{3,6,0}});
    limitRadius(watched,Vec3(0,0,6),Vec3(.95f,0,-.3122f),12,std::vector<Lit>{});
    assert(watched.draws.size()==3&&(inRange(watched,{{lamp(20,0,2,4)}})==Kept{0}));
    // Overlapping lamps, bodies of several draws and placed models, on a grid that crosses every range.
    Casters crowd;
    Placements models;
    for(int x=-9;x<=9;++x)for(int y=-9;y<=9;++y){
        const Vec3 root(x*2.1f,y*2.1f,float((x+y)%5));
        const uint32_t count=1+uint32_t(x+y+18)%3;
        for(unsigned part=0;part<2;++part){
            crowd.draws.push_back({crowd.draws.size(),0,crowd.roots.size(),count});
            for(uint32_t k=0;k<count;++k){crowd.roots.push_back(Vec3(root.x+k*9.f,root.y,root.z));crowd.axes.push_back(Upright);}
        }
        if((x*y)%7==3)models.push_back(model(root)[0]);
    }
    const auto dropped=sameReach(crowd,{{lamp(-6,-4,2,5)},{lamp(-3,-4,1,7)},{lamp(8,9,3,4)}},models);
    assert(dropped>100&&dropped<crowd.draws.size()-100);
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
// Whatever the exact limits keep, the test on the boxes must keep too. Returns how many of the draws it reads.
static size_t boxed(const std::vector<Vec3>& roots,const std::vector<Box>& boxes,const std::vector<Vec3>& known,const Vec3& eye,
                    const Vec3& forward,float yards,const std::vector<Lit>& lamps){
    Casters all;
    for(const auto* list:{&known,&roots})for(const auto& root:*list){
        all.draws.push_back({all.draws.size(),0,all.roots.size(),1});all.roots.push_back(root);all.axes.push_back(Upright);
    }
    limitRadius(all,eye,forward,yards,lamps);
    dropUnreachable(all,lamps);
    const auto keep=nearBoxes(boxes,known,eye,forward,yards,lamps);
    assert(keep.size()==boxes.size());
    for(const auto& draw:all.draws)assert(draw.command<known.size()||keep[draw.command-known.size()]);
    return size_t(std::count(keep.begin(),keep.end(),1));
}
static void boxes(){
    const Vec3 eye(0,0,6),forward(.95f,0,-.3122f),player(14.25f,0,0);
    const auto around=[](const Vec3& root,float size){return Box{Vec3(root.x-size,root.y-size,root.z),Vec3(root.x+size,root.y+size,root.z+2*size)};};
    const std::vector<Lit> lamps={{lamp(14,4,2,20)}};
    const auto one=[&](const Vec3& root,float yards,const std::vector<Vec3>& known={}){
        return boxed({root},{around(root,1)},known,eye,forward,yards,lamps);
    };
    assert(one({3,6,0},12)==1&&one({3,60,0},12)==0);
    // Near the player, who is or is not in the culling input, and past the radius around the camera.
    const Vec3 beside(20,9,0);
    assert(one(beside,12)==0&&one(beside,12,{player})==1);
    assert(boxed({beside,player},{around(beside,1),around(player,1)},{},eye,forward,12,lamps)==2);
    // No radius limit: only the lamp's range counts.
    assert(one(beside,0)==1&&one({14,-60,0},0)==0);
    // Inside the radius, but out of every lamp's range.
    assert(boxed({{-3,10,0}},{around({-3,10,0},1)},{},eye,forward,12,{{lamp(60,60,0)}})==0);
    // A torch's carrier stays at any distance.
    auto torch=lamp(20,60,2);torch.flags|=NorthlightLocalLights::Attached;
    assert(boxed({{20.8f,60,0}},{around({20.8f,60,0},1)},{},eye,forward,12,{{torch}})==1);
    // A box that says nothing about the place keeps every draw.
    const float bad=std::numeric_limits<float>::quiet_NaN();
    for(const Box& unusable:{Box{},Box{Vec3(5,5,5),Vec3(4,6,6)},Box{Vec3(bad,0,0),Vec3(1,1,1)}})
        assert(nearBoxes({around({3,60,0},1),unusable},{},eye,forward,12,lamps)==std::vector<char>({1,1}));
    // Random crowds, with origins at the edge of their box.
    unsigned seed=7;
    const auto random=[&](float low,float high){seed=seed*1664525u+1013904223u;return low+(high-low)*float(seed>>8)/16777216.f;};
    size_t read=0,total=0;
    for(unsigned crowd=0;crowd<400;++crowd){
        std::vector<Vec3> roots,known;std::vector<Box> bounds;std::vector<Lit> lit;
        for(unsigned i=0;i<60;++i){
            const Vec3 root(random(-90,90),random(-90,90),random(-5,10));
            const float size=random(.2f,6);
            roots.push_back(root);bounds.push_back(around(root,size));
            auto& box=bounds.back();const float shift=random(-size,size);
            box.low.x+=shift;box.high.x+=shift;
        }
        for(unsigned i=0;i<3;++i)known.push_back({random(-20,40),random(-10,10),random(-2,4)});
        for(unsigned i=0;i<4;++i){lit.push_back({lamp(random(-50,50),random(-50,50),random(0,8),random(4,25))});if(i==3)lit[i].light.flags|=NorthlightLocalLights::Attached;}
        read+=boxed(roots,bounds,known,eye,forward,12,lit);total+=roots.size();
    }
    assert(read*2<total);
    std::printf("boxes: %zu of %zu draws read\n",read,total);
}

static void keptFaces(){
    nlvk::LampKeptFaces<4> faces;
    uint64_t submitted=0,recording=0;
    unsigned invalid=0;
    const auto invalidate=[&](size_t slot){invalid|=1u<<slot;};
    faces.begin(recording,invalidate);
    faces.refresh(1);faces.drew(1,63);faces.forget(1,5);
    faces.refresh(2);faces.drew(2,63);
    submitted=recording;
    // Two passes in one primary can build on each other.
    faces.begin(recording,invalidate);
    assert(!invalid&&faces.kept[1]==58&&faces.kept[2]==63);
    faces.refresh(1);faces.drew(1,5);
    faces.begin(recording,invalidate);
    assert(!invalid&&faces.kept[1]==63);
    faces.refresh(3);faces.drew(3,63);faces.forget(3,8);
    assert(faces.kept[3]==55);
    // Abandon both passes. Only their two schedules must restart.
    recording=submitted;faces.begin(recording,invalidate);
    assert(invalid==10&&!faces.kept[1]&&!faces.kept[3]&&faces.kept[2]==63);
    // Even an actor-only recording or a cycle that redrew no scenery needs a retry.
    faces.refresh(2);recording=submitted;invalid=0;faces.begin(recording,invalidate);
    assert(invalid==4&&faces.kept[2]==63);
    // Dropping an actor merge makes that face dirty, not all its neighbours.
    faces.refresh(2);faces.forget(2,8);
    recording=submitted;invalid=0;faces.begin(recording,invalidate);
    assert(invalid==4&&faces.kept[2]==55);
    // A long run of abandoned writes must never alias a later recording.
    for(unsigned i=0;i<32;++i){
        faces.refresh(0);faces.drew(0,63);
        recording=submitted;invalid=0;faces.begin(recording,invalidate);
        assert(invalid==1&&!faces.kept[0]);
    }
}

static void drawGroups(){
    for(const bool indexed:{true,false}){
        const unsigned width=indexed?5:4;
        // Padded stride, nonzero base, vertex offsets and instance IDs.
        const uint32_t src[5][6]={{300,2,12,~4u,78},{300,1,14,9,83},{42,3,7,5,170},{3,6,33,8,2},{162,2,0,81,4}};
        std::vector<uint32_t> words{9},dest{77};
        snapshotDraws(words,reinterpret_cast<const unsigned char*>(src),5,sizeof src[0],width*4);
        assert(words.size()==1+5*width);
        for(unsigned bits=0;bits<32;++bits){
            std::vector<uint32_t> selected;
            std::vector<uint32_t> expected{77};
            unsigned runs=0,count=0;
            for(unsigned i=0;i<5;++i){
                if(!((bits>>i)&1))continue;
                if(!i||!((bits>>(i-1))&1))++runs;
                selected.push_back(i);
                ++count;
                expected.insert(expected.end(),src[i],src[i]+width);
            }
            dest.resize(1);
            const auto group=groupDraws(selected,indexed,5,words,{5,1},dest);
            if(runs<2)assert(!group.count&&dest.size()==1);
            else assert(group.count==count&&group.offset==4&&group.saved==runs-1&&dest==expected);
        }
        const std::vector<uint32_t> selected{0,2,4};
        dest.clear();
        assert(!groupDraws(selected,indexed,2,words,{5,1},dest).count);
        assert(!groupDraws(selected,indexed,5,words,{5,2},dest).count);
        assert(!groupDraws(selected,indexed,5,words,{5,SIZE_MAX},dest).count);
        assert(dest.empty());
        assert(!groupDraws(selected,indexed,5,words,{5,1},dest,1).count);
        assert(!groupDraws(selected,indexed,5,words,{5,1},dest,UploadBytes).count);
        const auto base=uint32_t(UploadBytes-3*width*4);
        assert(groupDraws(selected,indexed,5,words,{5,1},dest,base).offset==base);
        assert(!groupDraws(selected,indexed,5,words,{5,1},dest,base).count);
        dest.clear();
        dest.resize(UploadBytes/4-3*width);
        assert(groupDraws(selected,indexed,3,words,{5,1},dest).count==3);
        assert(dest.size()*4==UploadBytes);
        assert(!groupDraws(selected,indexed,3,words,{5,1},dest).count);
        assert(dest.size()*4==UploadBytes);
        dest.clear();
        snapshotDraws(dest,reinterpret_cast<const unsigned char*>(words.data()+1),5,width*4,width*4);
        assert(std::equal(dest.begin(),dest.end(),words.begin()+1,words.end()));
    }
}
int main(){drawGroups();keptFaces();boxes();reaching();radius();carriers();unreachable();budget();projection();std::puts("PASS lamp actor casters: reach, placed models, radius, carriers, lamp range, face budget, projection, boxes, kept faces");}
