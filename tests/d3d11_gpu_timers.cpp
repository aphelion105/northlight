#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

namespace nl11 {
using UINT64=unsigned long long;
struct LARGE_INTEGER {long long QuadPart;};
bool QueryPerformanceFrequency(LARGE_INTEGER *value) {value->QuadPart=1000;return true;}
bool QueryPerformanceCounter(LARGE_INTEGER *value) {value->QuadPart=123;return true;}
constexpr int S_OK=0,S_FALSE=1,E_FAIL=-1;
bool FAILED(int result) {return result<0;}
enum {D3D11_QUERY_TIMESTAMP_DISJOINT,D3D11_QUERY_TIMESTAMP,D3D11_ASYNC_GETDATA_DONOTFLUSH};
struct D3D11_QUERY_DESC {int type,flags;};
struct D3D11_QUERY_DATA_TIMESTAMP_DISJOINT {UINT64 Frequency;bool Disjoint;};
struct ID3D11Query {int status=S_OK;UINT64 tick=0;};
template<class T> struct ComPtr {
    T query{};
    T *Get() {return &query;}
};
struct ID3D11Device {
    int CreateQuery(const D3D11_QUERY_DESC *,ComPtr<ID3D11Query> *) {return S_OK;}
};
struct ID3D11DeviceContext {
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clocks{1000,false};
    void Begin(ID3D11Query *query) {query->status=S_OK;}
    void End(ID3D11Query *query) {query->status=S_OK;}
    // Even a failed query writes plausible data. Only S_OK permits publication.
    int GetData(ID3D11Query *query,D3D11_QUERY_DATA_TIMESTAMP_DISJOINT *data,std::size_t bytes,int flags) {
        assert(bytes==sizeof *data && flags==D3D11_ASYNC_GETDATA_DONOTFLUSH);
        *data=clocks;
        return query->status;
    }
    int GetData(ID3D11Query *query,UINT64 *data,std::size_t bytes,int flags) {
        assert(bytes==sizeof *data && flags==D3D11_ASYNC_GETDATA_DONOTFLUSH);
        *data=query->tick;
        return query->status;
    }
};
namespace log {
enum class level {info};
unsigned reports=0;
void message(level,const char *text) {
    assert(std::strstr(text,"gpuMs=3.000000 copies=2 qpc=123 qpcHz=1000"));
    ++reports;
}
}
#include "color_chain_timer.inc"
#include "contact_witness.inc"
}
#include "d3d11_fog_profile.h"

namespace nl11 {
void checkWitness(ID3D11DeviceContext &ctx) {
    ID3D11Query query{S_FALSE,999};
    bool pending=true;
    UINT64 count=17,reportedAt=40;
    const auto poll=[&] {
        if (pollWitness(&ctx,&query,pending,count)) reportedAt=41;
    };
    poll();
    assert(pending && count==17 && reportedAt==40);
    query.status=E_FAIL;
    poll();
    assert(!pending && count==17 && reportedAt==40);
    query.status=S_OK;
    poll();
    assert(!pending && count==17 && reportedAt==40);
    pending=true;
    query.tick=0;
    poll();
    assert(!pending && count==0 && reportedAt==41);
    pending=true;
    query.tick=75;
    assert(pollWitness(&ctx,&query,pending,count) && !pending && count==75);
}

void checkColor(ID3D11Device &device,ID3D11DeviceContext &ctx) {
    ColorChainTimer timer;
    assert(timer.init(&device));
    ID3D11Query *delayed[8]{};
    unsigned i=0;
    for (auto &sample:timer.samples) {
        sample.begin.Get()->tick=10;
        sample.end.Get()->tick=13;
        ColorChainTimer::end(&ctx,sample,true,2);
        ID3D11Query *queries[]{sample.disjoint.Get(),sample.begin.Get(),sample.end.Get()};
        delayed[i]=queries[i%3];
        delayed[i++]->status=S_FALSE;
    }
    assert(!timer.begin(&ctx) && !log::reports);
    for (auto *query:delayed) query->status=E_FAIL;
    auto *slot=timer.begin(&ctx);
    assert(slot && !log::reports);
    for (const auto &sample:timer.samples) assert(!sample.pending);
    ColorChainTimer::end(&ctx,*slot,true,2);
    slot->end.Get()->status=S_FALSE;
    timer.begin(&ctx);
    assert(slot->pending && !log::reports);
    slot->end.Get()->status=S_OK;
    timer.begin(&ctx);
    assert(!slot->pending && log::reports==1);
    ctx.clocks.Disjoint=true;
    ColorChainTimer::end(&ctx,*slot,true,2);
    timer.begin(&ctx);
    assert(!slot->pending && log::reports==1);
    ctx.clocks.Disjoint=false;
}

void checkFog(ID3D11Device &device,ID3D11DeviceContext &ctx) {
    FogGpuProfile timer;
    assert(timer.init(&device));
    unsigned reports=0;
    auto report=[&](const auto &sample,double march,double lamp,long long hz) {
        assert(sample.qpc.QuadPart==123 && march==1 && lamp==-1 && hz==1000);
        ++reports;
    };
    ID3D11Query *delayed[8]{};
    unsigned i=0;
    for (auto &sample:timer.samples) {
        for (unsigned j=0;j<FogGpuProfile::Count;++j) {
            sample.mark(&ctx,static_cast<FogGpuProfile::Stamp>(j));
            sample.stamp[j].Get()->tick=10+j;
        }
        FogGpuProfile::end(&ctx,sample);
        const unsigned which=i%(FogGpuProfile::Count+1);
        delayed[i]=which?sample.stamp[which-1].Get():sample.disjoint.Get();
        delayed[i++]->status=S_FALSE;
    }
    assert(!timer.begin(&ctx,report) && !reports);
    for (auto *query:delayed) query->status=E_FAIL;
    auto *slot=timer.begin(&ctx,report);
    assert(slot && !reports);
    for (const auto &sample:timer.samples) assert(!sample.pending);
    // The recovered slot has only a march. Ignore both unissued lamp queries.
    slot->mark(&ctx,FogGpuProfile::MarchBegin);
    slot->mark(&ctx,FogGpuProfile::MarchEnd);
    slot->stamp[FogGpuProfile::LampBegin].Get()->status=E_FAIL;
    FogGpuProfile::end(&ctx,*slot);
    slot->stamp[FogGpuProfile::MarchEnd].Get()->status=S_FALSE;
    timer.begin(&ctx,report);
    assert(slot->pending && !reports);
    slot->stamp[FogGpuProfile::MarchEnd].Get()->status=S_OK;
    timer.begin(&ctx,report);
    assert(!slot->pending && reports==1);
    ctx.clocks.Frequency=0;
    FogGpuProfile::end(&ctx,*slot);
    timer.begin(&ctx,report);
    assert(!slot->pending && reports==1);
}
}

int main() {
    nl11::ID3D11Device device;
    nl11::ID3D11DeviceContext ctx;
    nl11::checkWitness(ctx);
    nl11::checkColor(device,ctx);
    nl11::checkFog(device,ctx);
    std::puts("D3D11 color chain and fog query recovery passed");
}
