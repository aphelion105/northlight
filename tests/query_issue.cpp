#include "query_issue_platform.inc"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include "d3d9_stub.h"
#include "command_queue.h"
#include "command_stream.inl"
#include "stream_device.h"

using namespace NorthlightStream;

namespace NorthlightStream {
struct ReplayUploadTestAccess {
    static void poll(Replayer& r){r.pollQueries();}
};
}

namespace {
std::atomic<bool> releaseIssue{false};
StreamQuery* nestedEnd=nullptr;
void pump(){
    assert(inPumpedWait);
    if(nestedEnd&&!releaseIssue.load())assert(nestedEnd->Issue(D3::kIssueEnd)==D3D_OK);
    releaseIssue.store(true);
}
struct NativeQuery:IDirect3DQuery9 {
    std::atomic<DWORD> fail{0};
    std::atomic<unsigned> malformed{0};
    bool pending=false,paired=true,brokenBegin=false,stale=false;
    unsigned staleReads=0;
    DWORD payload=0;
    DWORD GetDataSize()override{return sizeof payload;}
    HRESULT Issue(DWORD flags)override{
        if(fail.load()==flags){
            // Hold the failing command until GetData actually waits for it.
            if(flags==D3::kIssueEnd)while(!releaseIssue.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));
            stale=true;
            brokenBegin=paired&&flags==D3::kIssueBegin;
            return flags==D3::kIssueBegin?D3DERR_INVALIDCALL:D3DERR_DEVICELOST;
        }
        if(flags==D3::kIssueBegin){brokenBegin=false;return D3D_OK;}
        if(brokenBegin){brokenBegin=false;return D3D_OK;}
        ++payload;stale=false;
        return D3D_OK;
    }
    HRESULT GetData(void* data,DWORD size,DWORD flags)override{
        const bool invalid=flags>D3::kGetDataFlush||(size&&(!data||size!=sizeof payload));
        if(invalid)++malformed;
        if(stale)++staleReads; // The failed Issue left the previous answer intact.
        if(pending&&!stale)return S_FALSE;
        if(invalid)return D3DERR_INVALIDCALL;
        if(size)std::memcpy(data,&payload,sizeof payload);
        return D3D_OK;
    }
};

bool eventPaths(){
    auto core=std::make_unique<StreamCore>();
    auto replay=std::make_unique<Replayer>(*core);
    StreamQuery q(core.get(),D3::kQEvent);
    NativeQuery native;
    core->reg.bindInner(&q,&native);
    native.pending=true;
    assert(replay->start());
    auto& stats=core->q.stats;
    DWORD data=99;
    assert(q.GetData(nullptr,0,D3::kGetDataFlush)==S_FALSE&&!get(stats.eventWaitTrips));
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    assert(q.GetData(nullptr,0,0)==S_FALSE);
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    assert(q.GetData(&data,4,0)==S_FALSE&&data==99&&get(stats.eventPending)==2);
    // A native driver can report pending before checking the buffer. Forward
    // malformed requests once with the original flags, never run the wait loop.
    assert(q.GetData(&data,3,D3::kGetDataFlush)==S_FALSE);
    assert(q.GetData(nullptr,4,D3::kGetDataFlush)==S_FALSE);
    assert(q.GetData(&data,4,2)==S_FALSE&&data==99);
    const unsigned malformed=native.malformed.load();
    const auto trips=get(stats.eventWaitTrips);
    assert(q.GetData(&data,0,D3::kGetDataFlush)==S_FALSE&&data==99);
    assert(get(stats.eventWaitTrips)==trips+1&&get(stats.eventPollCalls)>0);
    assert(runTask(*core,[&](StreamCore&){native.pending=false;ReplayUploadTestAccess::poll(*replay);}));
    const auto local=get(stats.eventLocal);
    for(DWORD flags:{DWORD(0),DWORD(D3::kGetDataFlush)}){
        data=99;
        assert(q.GetData(nullptr,0,flags)==D3D_OK);
        assert(q.GetData(&data,0,flags)==D3D_OK&&data==99);
        assert(q.GetData(&data,4,flags)==D3D_OK&&data==2);
    }
    assert(get(stats.eventLocal)==local+6);
    assert(q.GetData(&data,3,D3::kGetDataFlush)==D3DERR_INVALIDCALL);
    assert(q.GetData(nullptr,4,D3::kGetDataFlush)==D3DERR_INVALIDCALL);
    assert(q.GetData(&data,4,2)==D3DERR_INVALIDCALL);
    assert(q.GetData(&data,4,0)==D3D_OK&&data==2);
    replay->stop();
    std::printf("EVENT: pending malformed calls=%u wait trips=%llu\n",malformed,(unsigned long long)trips);
    return malformed==3&&!trips&&get(stats.eventWaitTrips)==1&&native.malformed.load()==6;
}

bool failure(unsigned type,bool pending,bool wrap=false){
    auto core=std::make_unique<StreamCore>();
    auto replay=std::make_unique<Replayer>(*core);
    StreamQuery q(core.get(),type);
    NativeQuery native;
    core->reg.bindInner(&q,&native);
    native.pending=pending;
    if(wrap){q.gen.store(UINT32_MAX-1);q.issueSeen=UINT32_MAX-1;}
    assert(replay->start());
    const auto poll=[&]{assert(runTask(*core,[&](StreamCore&){ReplayUploadTestAccess::poll(*replay);}));};
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    poll();
    DWORD data=99;
    if(!pending)assert(q.GetData(&data,4,0)==D3D_OK&&data==1);
    const auto hits=get(core->q.stats.expressQueryHits);
    data=99;
    releaseIssue=false;
    native.fail=D3::kIssueEnd;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    pumpHook=pump;
    const auto hr=q.GetData(&data,4,D3::kGetDataFlush);
    pumpHook=nullptr;
    assert(releaseIssue.load());
    const bool express=type==D3::kQEvent&&!wrap;
    assert(get(core->q.stats.expressQueryHits)==hits+unsigned(express));
    poll();
    const bool failed=hr==D3DERR_DEVICELOST&&data==99&&q.GetData(nullptr,0,0)==hr&&
        q.GetData(&data,4,0)==hr&&data==99;
    const bool status=q.GetData(&data,0,0)==hr&&q.GetData(&data,0,D3::kGetDataFlush)==hr&&data==99;
    core->coopState.store(D3DERR_DEVICELOST);
    const bool lost=q.GetData(&data,4,D3::kGetDataFlush)==D3DERR_DEVICELOST&&data==99;
    core->coopState.store(D3D_OK);
    bool clean=false;
    assert(runTask(*core,[&](StreamCore&){
        clean=!q.inPending&&!native.staleReads;
        native.fail=0;
    }));
    // Bad argument shapes still go through native validation.
    assert(q.GetData(&data,3,D3::kGetDataFlush)==D3DERR_INVALIDCALL);
    if(pending){
        assert(runTask(*core,[&](StreamCore& c){c.queryEpoch.fetch_add(1);native.stale=false;}));
        assert(q.GetData(&data,0,0)==S_FALSE);
        assert(q.GetData(&data,4,0)==S_FALSE);
        assert(runTask(*core,[&](StreamCore&){native.pending=false;}));
    }
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    assert(q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==2);
    replay->stop();
    std::printf("Query type=%u pending=%d wrap=%d failed=%d status=%d no_stale_read=%d\n",type,pending,wrap,failed,status,clean);
    return failed&&status&&lost&&clean;
}

bool resetNestedEnd(unsigned type){
    auto core=std::make_unique<StreamCore>();
    auto replay=std::make_unique<Replayer>(*core);
    StreamQuery q(core.get(),type);
    NativeQuery native;
    core->reg.bindInner(&q,&native);
    assert(replay->start());
    DWORD data=99;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK&&q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==1);
    // Reset is already queued. Its pumped wait records END before replay
    // advances the device epoch, so END actually fails in the new epoch.
    auto waitForEnd=[](void*,StreamCore&){
        while(!releaseIssue.load())std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    native.fail=D3::kIssueEnd;
    releaseIssue=false;nestedEnd=&q;pumpHook=pump;
    assert(runTask(*core,[&](StreamCore& c){waitForEnd(nullptr,c);c.queryEpoch.fetch_add(1);},Cmd::SyncReset));
    pumpHook=nullptr;
    assert(q.eventEpoch!=core->queryEpoch.load()&&q.gen.load()==2);
    data=99;
    const bool status=q.GetData(&data,0,0)==D3DERR_DEVICELOST&&data==99;
    core->coopState.store(D3DERR_DEVICELOST);
    const bool lost=q.GetData(nullptr,0,D3::kGetDataFlush)==D3DERR_DEVICELOST;
    const bool payload=q.GetData(&data,4,0)==D3DERR_DEVICELOST&&data==99;
    core->coopState.store(D3D_OK);
    // A successful END pumped after the GetData task was queued belongs
    // to the next read, even if the producer's generation has advanced.
    native.fail=0;releaseIssue=false;pumpHook=pump;
    Task block{waitForEnd,nullptr,Cmd::Quiesce};
    queueTask(*core,block);
    const bool ordered=q.GetData(&data,0,0)==D3DERR_DEVICELOST;
    pumpHook=nullptr;nestedEnd=nullptr;
    assert(q.gen.load()==3);
    assert(q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==2);
    replay->stop();
    std::printf("Query type=%u nested END status=%d lost=%d payload=%d ordered=%d stale_reads=%u\n",
                type,status,lost,payload,ordered,native.staleReads);
    return status&&lost&&payload&&ordered&&!native.staleReads;
}

bool generationReuse(unsigned type){
    auto core=std::make_unique<StreamCore>();
    auto replay=std::make_unique<Replayer>(*core);
    StreamQuery q(core.get(),type);
    NativeQuery native;
    core->reg.bindInner(&q,&native);
    assert(replay->start());
    const auto poll=[&]{assert(runTask(*core,[&](StreamCore&){ReplayUploadTestAccess::poll(*replay);}));};
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    poll();
    DWORD data=99;
    assert(q.GetData(&data,4,0)==D3D_OK&&data==1);
    // Model a long run of superseded queries without another published result.
    // The generation after zero must not alias the very first answer.
    assert(runTask(*core,[&](StreamCore&){q.issueSeen=UINT32_MAX;native.pending=true;}));
    q.gen=UINT32_MAX;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    poll();
    releaseIssue=true;
    native.fail=D3::kIssueEnd;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    poll();
    data=99;
    const bool valid=q.GetData(&data,4,0)==D3DERR_DEVICELOST&&data==99;
    replay->stop();
    std::printf("Query type=%u old generation isolated=%d\n",type,valid);
    return valid;
}

bool beginFailure(unsigned type,bool paired){
    auto core=std::make_unique<StreamCore>();
    auto replay=std::make_unique<Replayer>(*core);
    StreamQuery q(core.get(),type);
    NativeQuery native;
    native.paired=paired;
    // Unknown query sizes come from the backend during synchronous creation.
    if(!q.dataSize)q.dataSize=native.GetDataSize();
    core->reg.bindInner(&q,&native);
    assert(replay->start());
    DWORD data=99;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK&&q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==1);
    native.fail=D3::kIssueBegin;
    data=99;
    assert(q.Issue(D3::kIssueBegin)==D3D_OK);
    const bool open=q.GetData(&data,4,0)==D3DERR_INVALIDCALL&&data==99;
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    const auto hr=q.GetData(&data,4,D3::kGetDataFlush);
    const bool closed=paired?(hr==D3DERR_INVALIDCALL&&data==99):(hr==D3D_OK&&data==2);
    native.fail=0;
    if(paired)assert(q.Issue(D3::kIssueBegin)==D3D_OK);
    assert(q.Issue(D3::kIssueEnd)==D3D_OK);
    assert(q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==(paired?2u:3u));
    native.fail=D3::kIssueBegin;
    assert(q.Issue(D3::kIssueBegin)==D3D_OK);
    assert(runTask(*core,[&](StreamCore& c){
        c.queryEpoch.fetch_add(1);native.brokenBegin=false;native.fail=0;
    }));
    assert(q.Issue(D3::kIssueEnd)==D3D_OK&&q.GetData(&data,4,D3::kGetDataFlush)==D3D_OK&&data==(paired?3u:4u));
    replay->stop();
    std::printf("Query type=%u failed BEGIN open=%d closed=%d\n",type,open,closed);
    return open&&closed;
}
}

int main(){
    bool ok=eventPaths();
    ok&=beginFailure(D3::kQEvent,false);
    for(unsigned type:{D3::kQOcclusion,D3::kQDisjoint,13u,14u,15u,16u,17u,18u})ok&=beginFailure(type,true);
    for(unsigned type:{D3::kQEvent,D3::kQOcclusion}){
        ok&=failure(type,false);
        ok&=failure(type,true);
        ok&=failure(type,false,true);
        ok&=resetNestedEnd(type);
        ok&=generationReuse(type);
    }
    return ok?0:1;
}
