#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

namespace NorthlightActorPrepare {
unsigned pauses=0,allocations=0;
bool failCache=false,failReserve=false,failRetire=false;
// Turn an otherwise unbounded wait into a deterministic failed assertion.
void pause(){++pauses;}
struct Caches {
    Caches(){if(failCache)throw std::bad_alloc();++allocations;}
    struct Cache {void clear(){} void beginFrame(){}} sampled,bones;
};
struct DeclArena {};
struct Frame {float inverseView[16]{},camera[3]{};bool timed=false;};
template<class T> struct Worker {
    static constexpr unsigned Capacity=4096;
    static constexpr double WatchdogMs=5;
    bool stalled=false,timedOut=false;
    unsigned starts=0;
    bool begin(Frame,Caches&){++starts;return true;}
    void publish(const T*,size_t){}
    struct Stop {bool timedOut;};
    Stop stop(){timedOut=stalled;return {timedOut};}
    bool abandoned()const{return timedOut;}
    bool settled()const{return !stalled||pauses>=4;}
    bool rearm(){return false;}
};
}
namespace NorthlightActorDeformation {using Program=int;}
using DWORD=unsigned;
DWORD GetTickCount(){return 100;}
struct Renderer {
    struct Replay {uint64_t prepareStamp=0;bool shadowSelected=true,shadowSkinned=true;};
    std::vector<std::unique_ptr<Replay>> replays,prepareQuarantine;
    using Caches=NorthlightActorPrepare::Caches;
    using Decl=NorthlightActorPrepare::DeclArena;
    std::unique_ptr<Caches> prepareCaches=std::make_unique<Caches>(),prepareAbandonedCaches;
    std::unique_ptr<Decl> prepareDecls=std::make_unique<Decl>();
    std::vector<std::unique_ptr<Decl>> prepareQuarantinedDecls;
    using Program=std::shared_ptr<const int>;
    struct Shader {Program program;};
    std::map<unsigned,Shader> captureShaders;
    std::map<unsigned,Program> actorPrograms;
    struct Retired : std::vector<Program> {
        void reserve(size_t n){
            if(NorthlightActorPrepare::failRetire&&n>capacity())throw std::bad_alloc();
            std::vector<Program>::reserve(n);
        }
        void push_back(Program&& p){
            if(NorthlightActorPrepare::failRetire&&size()==capacity())throw std::bad_alloc();
            std::vector<Program>::push_back(std::move(p));
        }
    } retiredPrograms;
    struct Pins:std::vector<Program> {
        void reserve(size_t n){
            if(NorthlightActorPrepare::failReserve&&n>capacity())throw std::bad_alloc();
            std::vector<Program>::reserve(n);
        }
    } prepareQuarantinedPrograms;
    NorthlightActorPrepare::Worker<Replay> prepareWorker;
    enum class PrepareFrame {None,Worker,Inline,Joined};
    PrepareFrame prepareFrame=PrepareFrame::None;
    static constexpr unsigned prepareCores=8,PrepareRearms=4,PrepareRearmAfterMs=10000;
    unsigned prepareRearms=0,prepareAbandonTick=0,prepareFrameSerial=0,prepareCount=0;
    uint64_t prepareEpoch=1,prepareAbandonedEpoch=0;
    std::atomic<bool> prepareCachesStale{false};
    bool prepareOpened=false,prepareTimed=false,prepareOutputsReady=false,prepareMeterBegun=false,memoryPressure=false;
    struct {void beginFrame(bool,unsigned){}} prepareMeter;
    struct PrepareStats {const char* mode="inline";unsigned staleClears=0;} prepareStats;
    struct {bool actorShadows=true;} quality;
    struct Tuning {bool stableIdentity=true;};
    Tuning selectionTuning()const{return {};}
    bool profileSampled()const{return false;}
    NorthlightActorPrepare::Frame context;
    void logf(const char*,...){}
#include "watchdog_methods.inc"
    void insert(unsigned id){
#include "watchdog_insert.inc"
        captureShaders[id].program=actorPrograms[id]=std::make_shared<int>(id);
    }
    void retire(unsigned id){
        retireProgram(std::move(captureShaders.at(id).program));captureShaders.erase(id);
        retireProgram(std::move(actorPrograms.at(id)));actorPrograms.erase(id);
    }
    void recycleReplay(Replay* raw){
#include "watchdog_recycle.inc"
        delete raw;
    }
};

int main(){
    using namespace NorthlightActorPrepare;
    Renderer denied;
    failCache=true;
    denied.prepareOpen();
    const bool inlineOnly=!denied.prepareWorker.starts;
    denied.prepareWorker.stalled=true;
    denied.prepareQuiesce();
    failCache=false;

    Renderer pressure;
    pressure.prepareOpen();
    pressure.prepareQuiesce();
    pressure.prepareEndFrame();
    assert(pressure.prepareAbandonedCaches);
    const auto warmed=allocations;
    pressure.quality.actorShadows=false; // No more captures will open a worker frame.
    pressure.memoryPressure=true;
    pressure.updateRecoveryCacheLimits();
    assert(!pressure.prepareAbandonedCaches&&"idle spare survived memory pressure");
    pressure.quality.actorShadows=true;
    pressure.prepareOpen();
    assert(allocations==warmed&&pressure.prepareWorker.starts==1&&!pressure.prepareAbandonedCaches);
    pressure.prepareEndFrame();
    pressure.memoryPressure=false;
    pressure.prepareOpen();
    assert(pressure.prepareWorker.starts==2&&pressure.prepareAbandonedCaches);
    pressure.prepareQuiesce();

    Renderer normal;
    normal.insert(1);
    normal.prepareOpen();
    normal.prepareQuiesce();
    normal.prepareEndFrame();
    const auto warm=allocations;
    normal.prepareOpen();
    assert(normal.prepareWorker.starts==2&&allocations==warm);
    const auto* old=normal.prepareCaches.get();
    std::weak_ptr<const int> pin=normal.actorPrograms.at(1);
    // Both published records and non-selected constant donors must fit.
    for(unsigned i=0;i<normal.prepareWorker.Capacity;++i){
        normal.replays.push_back(std::make_unique<Renderer::Replay>());
        normal.replays.back()->shadowSelected=i%2;
        normal.preparePublish();
    }
    const auto room=normal.prepareQuarantine.capacity();
    failCache=failReserve=normal.prepareWorker.stalled=true;
    normal.memoryPressure=true;
    normal.updateRecoveryCacheLimits();
    assert(normal.prepareAbandonedCaches); // An open worker still needs its timeout reserve.
    normal.prepareQuiesce();
    normal.updateRecoveryCacheLimits();
    assert(normal.prepareAbandonedCaches.get()==old); // A timed-out worker owns the old caches.
    failCache=failReserve=false;
    normal.actorPrograms.clear();normal.captureShaders.clear();
    for(auto& rec:normal.replays)normal.recycleReplay(rec.release());
    normal.prepareEndFrame();
    const bool kept=normal.prepareAbandonedCaches.get()==old&&normal.prepareCaches.get()!=old&&
        !pin.expired()&&normal.prepareQuarantinedDecls.size()==1&&normal.prepareQuarantine.size()==normal.replays.size()&&
        normal.prepareQuarantine.capacity()==room;
    normal.prepareWorker.stalled=false;
    normal.prepareEndFrame();
    assert(pin.expired()&&normal.prepareQuarantinedDecls.empty()&&!normal.prepareAbandonedCaches&&normal.prepareQuarantine.empty());

    Renderer growth;
    growth.insert(1);
    std::weak_ptr<const int> original=growth.actorPrograms.at(1);
    growth.memoryPressure=true;
    growth.prepareOpen();
    assert(!growth.prepareWorker.starts&&!growth.prepareAbandonedCaches);
    growth.prepareEndFrame();
    growth.memoryPressure=false;
    failReserve=true;
    growth.prepareOpen();
    assert(!growth.prepareWorker.starts);
    growth.prepareEndFrame();
    failReserve=false;
    growth.prepareOpen();
    growth.prepareWorker.stalled=failReserve=true;
    growth.insert(2); // A second shader pair exceeds the original reservation.
    growth.actorPrograms.clear();growth.captureShaders.clear();
    const bool guarded=growth.prepareWorker.abandoned()&&!original.expired();
    growth.prepareWorker.stalled=false;
    growth.prepareEndFrame();
    assert(original.expired());
    Renderer retirement;
    retirement.insert(1);
    std::weak_ptr<const int> held=retirement.actorPrograms.at(1);
    failRetire=true;
    retirement.retire(1);
    assert(!held.expired());
    retirement.insert(2);
    const bool declined=!retirement.actorPrograms.count(2)&&!retirement.captureShaders.count(2);
    retirement.retiredPrograms.clear();
    const bool released=held.expired();
    failRetire=false;
    std::fprintf(stderr,"Retirement under pressure declined=%d released=%d\n",declined,released);
    assert(declined&&released);
    std::printf("Prepare pressure inline=%d retained=%d guarded=%d pauses=%u\n",inlineOnly,kept,guarded,pauses);
    return inlineOnly&&kept&&guarded&&!pauses?0:1;
}
