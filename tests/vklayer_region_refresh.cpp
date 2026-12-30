#include "light_emitter_overrides.h"
#include "region_retry.h"
#include <array>
#include <cassert>
#include <chrono>
#include <functional>
#include <future>
#include <memory>

namespace {
uint64_t clockMs=0;
unsigned launches=0;
bool failLaunch=false;
bool hold=false;
std::function<void()> complete;
template<class Work> auto launch(std::launch,Work work){
    ++launches;
    if(failLaunch)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    auto task=std::make_shared<std::packaged_task<decltype(work())()>>(std::move(work));
    auto result=task->get_future();
    if(hold)complete=[task]{(*task)();};
    else (*task)();
    return result;
}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=0;
int GetCurrentThread(){return 0;}
void SetThreadPriority(int,int){}
uint64_t GetTickCount64(){return clockMs;}
void logf(const char*,...){}
const std::filesystem::path layerDir="fixture/layer";
unsigned reads=0;
bool unreadable=false;
bool countedRead(const std::string& path,NorthlightLightOverrides::Metadata& result){
    ++reads;
    return !unreadable&&NorthlightLightOverrides::readMetadata(path,result);
}
struct EmitterControl {template<class Region> void publishRegion(const Region&){}} emitterControl;
}
namespace NorthlightLocalLightSelection {constexpr float VisibilityEnd=96.f;}
namespace NorthlightGI {
struct Vec3 {float x,y,z;};
Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
}
namespace NorthlightRegionalFog {
constexpr float RefreshDistance=64.f;
constexpr double WorldZero=17066.666666666668,TileSize=533.3333333333334;
struct Field {unsigned groundCells=0;};
struct Tile {int x,y;};
struct Region {std::vector<Tile> tiles;unsigned missing=0;};
enum class Data {Unknown,Missing,Partial,Error,Empty,Ready,Exception};
Data data=Data::Ready;
unsigned builds=0;
Region loadRegion(const std::string&,const std::string&,float x,float y){
    if(data==Data::Exception)throw std::bad_alloc();
    if(data==Data::Unknown)return {};
    if(data==Data::Missing)return {{},9};
    if(data==Data::Partial)return {{{31,31}},8};
    return {{{int(std::floor((WorldZero-y)/TileSize)),int(std::floor((WorldZero-x)/TileSize))}},8};
}
bool buildCachedField(const std::string&,const std::string&,NorthlightGI::Vec3,const Region&,Field& field,std::string&){
    ++builds;
    field.groundCells=data==Data::Ready?2:data==Data::Partial?1:0;
    return data!=Data::Error;
}
}
#include "region_refresh_subject.inc"

bool fogRecovery(NorthlightRegionalFog::Data initial,bool reject=false){
    using namespace NorthlightRegionalFog;
    nlvk::AtmosphereTerrain terrain;
    const float here[3]{};
    const auto poll=[&]{return terrain.update("cache","Azeroth",here);};
    data=initial;failLaunch=reject;
    poll();failLaunch=false;
    poll();
    const unsigned attempts=launches;
    data=Data::Ready;
    for(unsigned i=0;i<60;++i)poll();
    assert(launches==attempts);
    clockMs+=30000;
    poll();
    return bool(poll());
}

void fogControls(){
    using namespace NorthlightRegionalFog;
    nlvk::AtmosphereTerrain terrain;
    float eye[3]{};
    const auto update=[&](const char* map){
        terrain.update("cache",map,eye);
        return terrain.update("cache",map,eye);
    };
    // A neighbouring tile can produce a field before the central tile arrives.
    data=Data::Partial;
    assert(update("Azeroth")->groundCells==1);
    auto before=builds;
    clockMs+=1000;
    assert(update("Azeroth")->groundCells==1&&before==builds);
    clockMs+=30000;
    data=Data::Ready;
    assert(update("Azeroth")->groundCells==2);
    eye[0]=70;
    data=Data::Error;
    assert(update("Azeroth")); // Previous crop is still within the overlap.
    clockMs+=30000;
    data=Data::Empty;
    assert(!update("Azeroth")); // A valid empty field clears it.
    const auto empty=launches;
    clockMs+=30000;
    assert(!update("Azeroth")&&empty==launches);
    data=Data::Ready;hold=true;
    assert(!update("Kalimdor"));
    assert(!update("Northrend"));
    hold=false;complete();complete={};
    assert(!terrain.update("cache","Northrend",eye));
    assert(!terrain.published("Kalimdor",eye));
    assert(update("Northrend")&&!terrain.published("Azeroth",eye));
}
void writeLamp(const std::filesystem::path& file,bool empty=false){
    std::ofstream out(file,std::ios::binary);
    const uint32_t header[]={2,sizeof(NorthlightLocalLights::Light),empty?0u:1u};
    const NorthlightLocalLights::Light lamp={{0,0,0},{1,1,1},1,8,42,3,NorthlightLocalLights::CastShadow};
    out.write("FGL1",4);
    out.write(reinterpret_cast<const char*>(header),sizeof header);
    if(!empty)out.write(reinterpret_cast<const char*>(&lamp),sizeof lamp);
}
void writeMetadata(const std::filesystem::path& file,const std::string& name){
    std::ofstream out(file,std::ios::binary);
    const uint32_t header[]={1,1,1,1,uint32_t(name.size())};
    out.write("FGM1",4);
    out.write(reinterpret_cast<const char*>(header),sizeof header);
    out.put(5);out.put('x');
    out.write(name.data(),name.size());
    const uint32_t row[]={42,0,0,7,0};
    out.write(reinterpret_cast<const char*>(row),sizeof row);
}
int main(){
    using NorthlightRegionalFog::Data;
    const bool launchRetry=fogRecovery(Data::Ready,true);
    const bool tileRetry=fogRecovery(Data::Missing),fieldRetry=fogRecovery(Data::Error),workerRetry=fogRecovery(Data::Exception);
    assert(!fogRecovery(Data::Unknown)&&!fogRecovery(Data::Empty));
    Device dev;
    const auto root=layerDir.parent_path()/"world-cache"/"lights";
    std::filesystem::create_directories(root);
    const State here{"Azeroth"};
    refresh(&dev,here);
    writeLamp(root/"Azeroth.fgl");
    clockMs+=30000;
    refresh(&dev,here);
    const bool lamp=refresh(&dev,here)&&dev.catalogueLamps.resident.baseAll->size()==1;
    writeMetadata(root/"Azeroth.fgm","First");
    Device edited;
    refresh(&edited,here);refresh(&edited,here);
    auto& region=edited.catalogueLamps.resident;
    assert(region.metadata&&region.metadata->find(42)->name=="First");
    writeMetadata(root/"Azeroth.fgm","Second");
    clockMs+=30000;
    refresh(&edited,here);refresh(&edited,here);
    const bool metadata=region.metadata&&region.metadata->find(42)->name=="Second";
    const auto crop=region.baseAll;
    region.setNight(0.502f);
    assert(region.night==0.5f);
    clockMs+=30000;
    refresh(&edited,here);
    assert(region.baseAll==crop&&region.night==0.5f);
    writeLamp(root/"Azeroth.fgl",true);
    clockMs+=30000;
    assert(refresh(&edited,here)&&region.baseAll->empty()&&region.night<0);
    const auto before=launches;
    for(unsigned i=0;i<60;++i)refresh(&edited,here);
    assert(before==launches);
    hold=true;
    assert(!refresh(&edited,State{"Kalimdor"}));
    assert(refresh(&edited,here));
    hold=false;complete();complete={};
    assert(refresh(&edited,here)&&region.map=="Azeroth");
    fogControls();
    // A read failure must not cause another full metadata parse for every
    // 48-yard step. A new file revision can bypass the delay immediately.
    Device moving;
    unreadable=true;
    refresh(&moving,here);
    auto& local=moving.catalogueLamps.resident;
    const auto attempts=reads;
    assert(local.metadataMissing);
    refresh(&moving,State{"Azeroth",{50,0,0}});
    assert(reads==attempts&&local.metadataMissing);
    unreadable=false;
    writeMetadata(root/"Azeroth.fgm","Updated");
    refresh(&moving,here);
    assert(reads==attempts+1&&local.metadata&&!local.metadataMissing);
    std::fprintf(stderr,"stationary recovery: launch=%d tiles=%d field=%d exception=%d catalogue=%d metadata=%d\n",
                 launchRetry,tileRetry,fieldRetry,workerRetry,lamp,metadata);
    return launchRetry&&tileRetry&&fieldRetry&&workerRetry&&lamp&&metadata?0:1;
}
