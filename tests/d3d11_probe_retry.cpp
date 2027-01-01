#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>
#include "scene_coverage.h"

namespace NorthlightGI {
struct Vec3 {
    float x,y,z;
    Vec3(float a=0,float b=0,float c=0):x(a),y(b),z(c){}
};
Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
struct BVH {};
struct DetailProbeVolume {};
struct ProbeAtlasDelta {};
struct PointLight {
    bool rejectCopy=false;
    PointLight()=default;
    PointLight(const PointLight& point){if(point.rejectCopy)throw std::bad_alloc();}
    PointLight& operator=(const PointLight&)=default;
};
constexpr int ProbeCascadeCount=2;
}
namespace NorthlightAuroraSource { struct Snapshot {unsigned revision=0;}; }
namespace NorthlightWmoContext { struct Lighting { float lightDirection[3]{},direct[3]{},ambient[3]{}; }; }
namespace NorthlightQuality {
struct Settings { int giStrength=1,giPrelitMix=0,giBrightness=0,giRoomLightRetention=0; };
float giIntensity(Settings){return 1;}
}
namespace NorthlightUnlitReceiver { float removableFill(int){return 0;} }
using ULONGLONG=uint64_t;
struct ID3D11Device {};
struct ID3D11ShaderResourceView {};
template<class T> using ComPtr=T*;

using Mesh=NorthlightGI::BVH;
using Detail=NorthlightGI::DetailProbeVolume;
enum class Fault { None,Empty,Thrown,Launch,Allocation,Upload,Detail };
struct Inputs {
    ULONGLONG now=100;
    Fault fault=Fault::None;
    unsigned launches=0,uploads=0,details=0;
    std::shared_ptr<Detail> detail;
    bool delay=false,rejectName=false;
    std::function<void()> complete;
} test;
ULONGLONG GetTickCount64(){return test.now;}
template<class Worker,class Owner,class Request>
auto launch(std::launch,Worker work,Owner *owner,const Request &request,bool rebuild) {
    ++test.launches;
    if(test.fault==Fault::Launch)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    if(test.fault==Fault::Allocation)throw std::bad_alloc();
    using Bank=decltype((owner->*work)(request,rebuild));
    auto promise=std::make_shared<std::promise<Bank>>();
    if(test.fault==Fault::Thrown)promise->set_exception(std::make_exception_ptr(std::bad_alloc()));
    else {
        Bank result{};
        result.request=request;
        if(test.fault!=Fault::Empty){
            result.geometry=std::make_shared<Mesh>();
            result.geometryBuild.id=test.launches;
            result.size=1;
            result.detail=test.detail;
        }
        if(test.delay)test.complete=[promise,bank=std::move(result)]() mutable {promise->set_value(std::move(bank));};
        else promise->set_value(std::move(result));
    }
    return promise->get_future();
}
struct ProbeTextures {
    using Layers=int;
    unsigned atlasSize=0;
    ID3D11ShaderResourceView regular,detail;
    ComPtr<ID3D11ShaderResourceView> maps[7]{};
    std::array<float,8> detailWindow{};
    bool upload(ID3D11Device*,const std::string&,unsigned n,Layers,float,const NorthlightGI::ProbeAtlasDelta&){
        ++test.uploads;
        if(test.fault==Fault::Upload)return false;
        atlasSize=n;maps[0]=&regular;return true;
    }
    bool uploadDetail(ID3D11Device*,const std::shared_ptr<const Detail>& bank,float){
        maps[6]=nullptr;
        if(!bank)return true;
        ++test.details;
        if(test.fault==Fault::Detail)return false;
        maps[6]=&detail;return true;
    }
};
struct MapName : std::string {
    MapName()=default;
    MapName(const char* name){*this=name;}
    MapName& operator=(const char* name){
        if(test.rejectName)throw std::bad_alloc();
        std::string::operator=(name);return *this;
    }
};
struct WorkerMap {
    bool fail=false;
    std::string key;
    bool operator==(const std::string& map)const{return key==map;}
    void operator=(const std::string& map){if(fail)throw std::bad_alloc();key=map;}
};
struct ProbeLights {
    bool fail=false;
    std::string key;
    void world(const std::string& map,NorthlightGI::Vec3){key=map;if(fail)throw std::bad_alloc();}
    void captured(const std::vector<NorthlightGI::PointLight>&){}
};
#include "probe_retry_subject.inc"

unsigned errors=0;
#define CHECK(expr) do{if(!(expr)){std::printf("line %u: %s\n",unsigned(__LINE__),#expr);++errors;}}while(false)
struct Fixture {
    nl11::Probes probes;
    NorthlightWmoContext::Lighting sky{};
    std::vector<NorthlightGI::PointLight> points;
    float rows[90][4]{};
    Fixture(){test={};}
    bool get(const char *map,float x=0,std::shared_ptr<Mesh> moving={},std::shared_ptr<Mesh> captured={}){
        float eye[]={x,0,0};
        auto views=probes.acquire(nullptr,map,eye,sky,{},rows,std::move(moving),std::move(captured),points);
        return views&&views[0];
    }
};
int main(){
    for(int failure=0;failure<3;++failure){
        Fixture f;
        auto& p=f.probes;
        nl11::Probes::Request a,b;
        a.map="A";b.map="B";
        CHECK(p.load(a)&&p.currentGeometryBuild.id==1);
        if(failure==0)p.lights.fail=true;
        else p.geometryMap.fail=true;
        if(failure==2)b.captured=std::make_shared<Mesh>();
        try{p.load(b); CHECK(false && "worker failure not reached");}catch(const std::bad_alloc&){}
        p.lights.fail=p.geometryMap.fail=false;
        CHECK(p.load(a)&&p.currentGeometryBuild.id==2&&p.lights.key=="A");
    }
    try{
        Fixture f;
        f.points.resize(1);
        CHECK(!f.get("A")&&f.get("A"));
        f.points[0].rejectCopy=true;
        CHECK(f.get("A")&&test.launches==1);
        CHECK(!f.get("B")&&test.launches==1);
        f.points[0].rejectCopy=false;
        CHECK(!f.get("B")&&test.launches==1);
        test.now+=5000;
        CHECK(!f.get("B")&&f.get("B")&&test.launches==2);
    }catch(const std::bad_alloc&){CHECK(false && "unexpected point copy or escaped allocation error");}
    try{
        const char* name="A captured menu scene with a long identity";
        Fixture f;
        CHECK(!f.get(name)&&f.get(name));
        test.rejectName=true;
        CHECK(f.get(name)&&test.launches==1); // A hit needs no owning string.
        CHECK(!f.get("B")&&test.launches==1);
        test.rejectName=false;
        CHECK(!f.get("B")&&f.get("B")&&test.launches==2);
        test.delay=true;
        CHECK(!f.get(name));
        test.rejectName=true;
        CHECK(!f.get("C"));
        test.rejectName=test.delay=false;
        test.complete();
        CHECK(!f.get(name)&&test.uploads==2);
        CHECK(f.get(name)&&test.uploads==3);
    }catch(const std::bad_alloc&){CHECK(false&&"map allocation escaped acquire");}
    for(auto failure:{Fault::Empty,Fault::Thrown,Fault::Launch,Fault::Allocation,Fault::Upload})try{
        Fixture f;
        test.fault=failure;
        CHECK(!f.get("A"));
        CHECK(!f.get("A"));
        test.fault=Fault::None;
        ++test.now;
        CHECK(!f.get("A",1,std::make_shared<Mesh>())&&test.launches==1);
        CHECK(!f.get("B")&&test.launches==2);
        CHECK(f.get("B")&&f.probes.sceneFor("B")&&!f.probes.sceneFor("A"));
    }catch(const std::bad_alloc&){CHECK(false && "launch error escaped acquire");}
    for(auto failure:{Fault::Empty,Fault::Thrown,Fault::None}){
        Fixture f;
        test.fault=failure;
        CHECK(!f.get("A"));
        test.fault=Fault::None;
        CHECK(!f.get("B")&&test.launches==2&&test.uploads==0);
        CHECK(f.get("B")&&test.uploads==1);
    }
    {
        Fixture f;
        test.delay=true;
        CHECK(!f.get("A")&&!f.get("B")&&test.launches==1);
        CHECK(f.probes.stop.load());
        test.delay=false;
        test.complete();
        CHECK(!f.get("A")&&test.uploads==0&&test.launches==2);
        CHECK(!f.probes.stop.load());
        CHECK(f.get("A")&&test.uploads==1);
    }
    {
        Fixture f;
        test.delay=true;
        CHECK(!f.get("A")&&!f.get("A",4,std::make_shared<Mesh>()));
        CHECK(!f.get("A",96)&&!f.probes.stop.load());
        CHECK(!f.get("A",500)&&f.probes.stop.load());
        CHECK(!f.get("A",2)&&f.probes.stop.load()&&test.launches==1);
        test.delay=false;
        test.complete();
        CHECK(!f.get("A",2)&&test.uploads==0&&test.launches==2);
        CHECK(!f.probes.stop.load()&&f.get("A",2)&&test.uploads==1);
    }
    for(auto failure:{Fault::Empty,Fault::Upload}){
        Fixture f;
        CHECK(!f.get("A")&&f.get("A"));
        auto good=f.probes.sceneFor("A");
        test.fault=failure;
        CHECK(f.get("A",12)&&f.get("A",12));
        CHECK(good&&f.probes.sceneFor("A")==good);
        CHECK(f.probes.geometryPublication("A")&&f.probes.geometryPublication("A")->id==1);
        test.fault=Fault::None;
        test.now+=4999;
        CHECK(f.get("A",12)&&test.launches==2);
        ++test.now;
        CHECK(f.get("A",12)&&test.launches==3);
        CHECK(f.get("A",12)&&f.probes.sceneFor("A")!=good);
    }
    {
        Fixture f;
        test.fault=Fault::Empty;
        CHECK(!f.get("A")&&!f.get("A"));
        test.fault=Fault::None;
        CHECK(!f.get("A",96)&&test.launches==2);
        CHECK(f.get("A",96));
    }
    {
        Fixture f;
        test.fault=Fault::Empty;
        auto scene=std::make_shared<Mesh>();
        std::weak_ptr<Mesh> old=scene;
        CHECK(!f.get("Menu",0,{},scene)&&!f.get("Menu",0,{},scene));
        scene.reset();
        CHECK(old.expired());
        test.fault=Fault::None;
        scene=std::make_shared<Mesh>();
        CHECK(!f.get("Menu",0,{},scene)&&test.launches==2);
        CHECK(f.get("Menu",0,{},scene));
    }
    {
        Fixture f;
        test.detail=std::make_shared<Detail>();
        CHECK(!f.get("A")&&f.get("A")&&f.rows[66][3]==1);
        test.detail=std::make_shared<Detail>();
        test.fault=Fault::Detail;
        CHECK(!f.get("B")&&f.get("B")&&f.rows[66][3]==0);
        CHECK(f.probes.sceneFor("B")&&!f.probes.sceneFor("A"));
        test.fault=Fault::None;
        test.now+=4999;
        CHECK(f.get("B")&&test.details==2);
        ++test.now;
        CHECK(f.get("B")&&test.details==3&&f.rows[66][3]==1);
        CHECK(test.launches==2&&test.uploads==2);
    }
    std::printf("D3D11 probe acquisition failures: %u\n",errors);
    return errors?1:0;
}
