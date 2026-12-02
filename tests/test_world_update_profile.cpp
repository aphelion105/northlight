#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace NorthlightStream {
unsigned long long nowNs(){static unsigned long long clock=0;return ++clock;}
}
static std::vector<std::string> rows;
static void logf(const char* fmt,...){
    char row[2048];va_list args;va_start(args,fmt);
    const int count=std::vsnprintf(row,sizeof row,fmt,args);va_end(args);
    assert(count>0&&size_t(count)<sizeof row);rows.emplace_back(row);
}
#include "world_update_profile.h"

int main(){
    using P=NorthlightWorldUpdateProfile;
    P profile;
    assert(!profile.begin(0,7,false));
    profile.event({"GI","disabled"});profile.report(0);assert(rows.empty());
    auto* f=profile.begin(0,7,true);
    P::FogKeys keys{};keys.fill(P::HashSeed);
    profile.fog(*f,keys,false);
    ++keys[P::Camera];++keys[P::Field];
    profile.fog(*f,keys,false);profile.fog(*f,keys,true);
    ++f->n[P::WorldCalls];f->n[P::PageBytes]=131;f->build=42;
    for(unsigned i=0;i<100;++i)profile.event({"GI","partial",i});
    profile.finish();profile.report(0);
    assert(rows[1].find("rendererFrameKnown=0")!=std::string::npos);
    const auto check=[](const char* field){assert(rows.back().find(field)!=std::string::npos);};
    check("event=frame");check("device=7 epoch=1 rendererFrame=0");check("droppedEvents=4");
    check("buildId=42");check("fogUpdates=2 fogReuses=1 fogComparisons=2 fogCamera=1 fogLighting=0 fogMedium=0 fogShadow=0 fogField=1");
    const auto reported=rows.size();profile.report(0);assert(rows.size()==reported);
    for(unsigned i=1;i<120;++i){profile.begin(i,7,true);profile.finish();}
    check("event=window");check("firstFrame=0 samples=120");check("pageBytes=131");
    check("worldCalls=1 worldSkipped=119");check("droppedEvents=4");
    for(unsigned i=120;i<=256;++i){profile.begin(i,7,true);profile.finish();}
    profile.report(0);check("event=unavailable");
    const auto lost=rows.size();profile.report(0);assert(rows.size()==lost);
    profile.report(1);check("event=frame");check("droppedEvents=0");
    profile.reset("device-reset");
    f=profile.begin(1,7,true);profile.event({"GI","request",5},f);
    profile.fog(*f,keys,false);profile.finish();profile.report(1);
    check("epoch=2 rendererFrame=1");check("fogComparisons=0");
    assert(rows[rows.size()-2].find("rendererFrame=1 rendererFrameKnown=1")!=std::string::npos);
    std::puts("PASS world update history, slow-frame deduplication, event loss, fog comparisons and Reset epochs");
}
