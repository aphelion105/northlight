// Drive the real replay walk and its world-pass call site with one actor and a controlled clock.
#include "probe_request.h"
#include <chrono>
#include <cstdio>
#include <mutex>
#include <new>
#include <unordered_map>

namespace NorthlightGI {
Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
}
namespace nlvk {
enum class Family{Gi};
struct CpuFamilyScope {explicit CpuFamilyScope(Family){}};
struct FrameState {const char* map;float position[3]{};int projection=1;};
struct AoSettings {struct {bool dynamicProbes=true;} gi;};
struct ProbeGi {
    using V=NorthlightGI::Vec3;
#include "probe_root_state.inc"
};
}
namespace {
using Clock=std::chrono::steady_clock;
Clock::time_point now;
Clock::time_point fixtureSteadyNow(){return now;}
std::mutex replayLock;
struct ReplayOp {
    enum {Actor} kind=Actor;
    struct {bool args=false;} indirect;
    unsigned instances=1,primitives=1;
};
struct ReplayList {
    bool broken=false,active=true,actorDraws=true,inheritedPass=true;
    ReplayOp ops[1];
};
struct OpenPass {unsigned secondaries[1]={1};};
struct Device {
    nlvk::ProbeGi probeGi;
    std::unordered_map<unsigned,std::shared_ptr<ReplayList>> replayLists{{1,std::make_shared<ReplayList>()}};
    unsigned walks=0;
    float x=1,result=-1;
    bool fail=false;
};
struct IndirectRead {std::vector<float> roots;};
bool readIndirect(Device*,const ReplayOp&,const nlvk::FrameState&,IndirectRead&){return false;}
bool actorProjectionMatches(Device*,const ReplayOp&,int){return true;}
struct ActorRecord {bool hasRoot;float root[3];};
ActorRecord readActorRecord(Device* dev,const ReplayOp&,const nlvk::FrameState&){
    ++dev->walks;
    if(dev->fail)throw std::bad_alloc();
    return {dev->x!=0,{dev->x,0,0}};
}
#include "actor_probe_roots.inl"

void probeGiRequest(Device* dev,const nlvk::FrameState&,const nlvk::AoSettings&,int,
                    const std::vector<NorthlightGI::Vec3>& roots,int,int,int){
    dev->result=roots.empty()?0:roots.front().x;
}
float frame(Device* dev,const char* map,int ms,bool probeGiEnabled=true,bool dynamic=true){
    now=Clock::time_point{}+std::chrono::milliseconds(ms);
    const nlvk::FrameState state{map};
    const OpenPass pass;
    const nlvk::AoSettings s{{dynamic}};
    const int probeDirectScale=0,skyFrame=0,moonClouds=0,auroraGiSource=0;
    dev->result=-1;
#include "probe_root_call.inc"
    return dev->result;
}
}

int main(){
    unsigned errors=0;
#define CHECK(test) do{if(!(test)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#test);++errors;}}while(false)
    Device a,b;
    char map[]="A";
    CHECK(frame(&a,map,1000)==1);
    a.x=2;
    CHECK(frame(&a,"A",1199)==1&&a.walks==1);
    CHECK(frame(&a,"A",1200)==2&&a.walks==2);
    b.x=6;
    CHECK(frame(&b,"A",1200)==6);
    map[0]='B';
    a.x=0;
    CHECK(frame(&a,map,1201)==0);
    a.x=3;
    CHECK(frame(&a,"B",1202)==0);
    CHECK(frame(&a,"A",1203)==3);
    CHECK(frame(&b,"A",1204)==6&&b.walks==1);

    CHECK(frame(&a,"A",1205,false)==-1);
    a.x=4;
    CHECK(frame(&a,"A",1206)==4);
    CHECK(frame(&a,"A",1207,true,false)==0);
    a.x=5;
    CHECK(frame(&a,"A",1208)==5);
    const auto walks=a.walks;
    CHECK(frame(&a,nullptr,1209)==-1&&a.walks==walks);
    a.x=6;
    CHECK(frame(&a,"A",1210)==6);
    CHECK(frame(&a,"",1211)==-1);
    a.x=7;
    CHECK(frame(&a,"A",1212)==7);

    a.fail=true;
    try{CHECK(frame(&a,"A",1412)==0);}
    catch(const std::bad_alloc&){CHECK(false&&"actor replay failure escaped the GI request");}
    a.fail=false;a.x=8;
    CHECK(frame(&a,"A",1413)==8);
    a.x=9;
    CHECK(frame(&a,"A",0)==9); // Rewound fixture clock, epoch is a valid sample.
    a.x=10;
    CHECK(frame(&a,"A",199)==9);
    CHECK(frame(&a,"A",200)==10);
    return errors?1:0;
}
