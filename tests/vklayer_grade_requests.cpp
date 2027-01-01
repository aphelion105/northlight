#include "regional_appearance_state.h"
#include <cassert>
#include <cstdio>

using Keys=NorthlightTone::BakeKeys;
using Result=NorthlightGradeLut::Result;
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;

struct ControlledWorker {
    Keys wanted{};
    unsigned calls=0;
    mutable unsigned polls=0;
    bool failStart=false,failBake=false;
    std::shared_ptr<Result> completed;
    uint64_t request(const Keys& keys){
        ++calls;wanted=keys;failBake=false;completed.reset();
        return failStart?0:calls;
    }
    bool failed(const Keys& keys,std::array<char,80>&)const{return failBake&&wanted==keys;}
    std::shared_ptr<const Result> ready(const Keys& keys)const{
        ++polls;
        return completed&&completed->keys==keys?completed:nullptr;
    }
    void finish(const Keys& keys){
        completed=std::make_shared<Result>();completed->keys=keys;
    }
};

int main(){
    ControlledWorker worker;
    NorthlightGradeLut::Requests requests;
    auto now=Clock::time_point{};
    const auto request=[&](const Keys& keys){return requests.resolve(worker,keys,now);};
    Keys a{},b{},c{};
    a[0].strength=512;b[0].strength=1024;c[0].strength=2048;
    assert(!request(a)&&!request(a)&&worker.calls==1);
    assert(!request(b)&&worker.wanted==b);
    assert(!request(c)&&worker.wanted==c);
    worker.finish(a); // Obsolete completion while C is still pending.
    assert(!request(c)&&worker.calls==3);
    worker.finish(c);
    assert(request(c)==worker.completed&&worker.calls==3);
    const auto polls=worker.polls;
    for(unsigned i=0;i<100;++i)assert(request(c)==worker.completed);
    assert(worker.polls==polls); // Immutable completion stays available without the worker mutex.

    worker.failStart=true;
    assert(!request(a));
    const auto attempts=worker.calls;
    now+=249ms;
    assert(!request(a)&&worker.calls==attempts);
    worker.failStart=false;
    now+=1ms;
    assert(!request(a)&&worker.calls==attempts+1);

    // An asynchronous bake failure during the retry also backs off.
    worker.failBake=true;
    assert(!request(a));
    now+=499ms;
    assert(!request(a)&&worker.calls==attempts+1);
    now+=1ms;
    assert(!request(a)&&worker.calls==attempts+2);
    worker.finish(a);
    assert(request(a)==worker.completed&&worker.completed->keys==a);

    worker.failStart=true;
    assert(!request(b));
    for(auto wait:{250ms,500ms,1000ms,2000ms,4000ms,4000ms}){
        const auto count=worker.calls;
        now+=wait-1ms;
        assert(!request(b)&&worker.calls==count);
        now+=1ms;
        assert(!request(b)&&worker.calls==count+1);
    }
    worker.failStart=false;
    assert(!request(c)&&worker.wanted==c); // Backoff belongs to B only.
    worker.finish(c);
    assert(request(c)==worker.completed);

    // Exercise the real asynchronous worker too. A short burst must converge
    // on A even if the first A bake finishes while B or C is being requested.
    NorthlightGradeLut::Requests burst;
    NorthlightGradeLut::Worker real;
    for(const auto& keys:{a,b,c,a}){
        auto result=burst.resolve(real,keys,now);
        assert(!result||result->keys==keys);
    }
    const auto until=Clock::now()+5s;
    std::shared_ptr<const Result> result;
    while(!(result=burst.resolve(real,a,now))&&Clock::now()<until)std::this_thread::sleep_for(1ms);
    assert(result&&result->keys==a&&result->volumes[0]&&result->volumes[0]->key==a[0]);
    assert(!real.ready(b)&&!real.ready(c));
    std::puts("PASS latest regional grade, bounded retry and asynchronous publication");
}
