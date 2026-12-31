#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Check production replay admission against an independent per-face oracle."""
from pathlib import Path
import os
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

source = fp.src('world_point_rendering.inl').read_text(encoding='utf-8')
start = source.index('            if(withReplays){', source.index('const int64_t candidatesStart='))
current = source[start:source.index('\n            if(pointTimed)', start)]
replays = fp.src('world_point_replays.inl').read_text(encoding='utf-8')
order = (source[source.index('    using PointPaletteGeometry='):source.index('    UINT pointPrimitiveLimit=')]
         + replays[replays.index('    unsigned pointPaletteSpan('):replays.index('    bool pointSingleBonePacket(')]
         + replays[replays.index('    static PointPaletteGeometry pointPaletteGeometry('):replays.index('    void planPointSkinPages(')]
         + replays[replays.index('    void pointOrderReplays('):replays.index('    bool pointPaletteResources(')])
harness = r'''
#define NOMINMAX
#include "point_replay_casters.h"
#include <array>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using UINT=unsigned;
struct Bounds{float low[3]={},high[3]={};bool valid=true;};
namespace NorthlightReplayBounds {using Bounds=::Bounds;}
struct Fixture{
    NorthlightPointShadow::ReplayCasters pointReplayCasters;
    struct Replay{Bounds pointBounds;bool shadowSkinned=false;};
#ifdef _WIN32
    // Inject independent boxes and face masks. The real transforms are
    // covered by the shader fixtures. The admission loop owns the order.
    unsigned refinements=0;
    const Replay* narrowed=nullptr;
    bool pointSkinBox(const Replay& item,Bounds& out){
        ++refinements;
        if(&item!=narrowed)return false;
        assert(item.shadowSkinned&&item.pointBounds.valid);
        out=item.pointBounds;out.low[0]=out.high[0]=10.f;
        return true;
    }
    struct Clusters{
        bool ready=false;
        std::vector<unsigned char> visited;
        void begin(size_t n){if(!ready){visited.resize(n);ready=true;}}
        bool firstVisit(size_t i){assert(ready&&i<visited.size());if(visited[i])return false;visited[i]=1;return true;}
        size_t partial=SIZE_MAX,empty=SIZE_MAX;
        unsigned mask(size_t i,const NorthlightPointShadow::FaceClip&,unsigned requested)const{
            assert(ready);
            return i==empty?0:i==partial?(requested&21):requested;
        }
    } pointRigidClusters;
    bool memoryPressure=false;
    unsigned prepared=0;
    void pointPrepareRigidCluster(size_t){++prepared;}
#endif
    struct Work{unsigned unboundedSkinned=0,unboundedRigid=0;} pointWork;
    std::vector<std::unique_ptr<Replay>> replays;
    std::array<std::vector<size_t>,6> pointReplayCandidates;
    unsigned pointCulled=0,policy=0,pointOrderCalls=0;
    std::vector<size_t> pointReplayOrder;bool pointReplayOrderReady=false;
    size_t excludedLampReplay=SIZE_MAX;
    struct Lamp {struct {bool lampTriangles=true;} placed;};
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    NorthlightJobs::System replayJobs_;
    const std::thread::id owner=std::this_thread::get_id();
#endif
    bool enableJobs=false;
    struct WorldTriangles {bool parallel=false;std::vector<unsigned> builds;unsigned initialized=0;void prepare(size_t){++initialized;}};
    template<class Placed> void pointFinishShellBuilds(WorldTriangles&,const Placed&,int&){assert(false);}
    Lamp pointLampReplay(int,const std::vector<size_t>&){return {};}
    bool pointKeepLampReplay(size_t index,int,const Lamp&,int&,WorldTriangles* world){
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        assert(std::this_thread::get_id()==owner);
#endif
        assert(world&&world->initialized==1);return index!=excludedLampReplay;
    }
    void pointOrderReplays(){++pointOrderCalls;pointReplayOrderReady=policy!=0;
        pointReplayOrder.resize(replays.size()-(policy==2));
        for(size_t i=0;i<pointReplayOrder.size();++i)pointReplayOrder[i]=policy==1?replays.size()-i-1:i;}

    void pointAppendCandidates(std::array<std::vector<size_t>,6>& lists,size_t index,unsigned mask,unsigned faces){
        for(unsigned face=0;face<6;++face)if(faces&(1u<<face)){if(mask&(1u<<face))lists[face].push_back(index);else ++pointCulled;}}
    void add(bool valid,bool outside,bool skin=false){
        auto p=std::make_unique<Replay>();p->pointBounds.valid=valid;
        p->pointBounds.low[0]=p->pointBounds.high[0]=outside?10.f:0.f;
        p->shadowSkinned=skin;replays.push_back(std::move(p));}
    void newLoop(unsigned faces,bool withReplays,unsigned admitted=63){
        for(auto& list:pointReplayCandidates)list.clear();
        pointCulled=0;
        pointWork={};
        float matrices[6][16]={};
        for(unsigned face=0;face<6;++face){
            auto& m=matrices[face];
            m[0]=m[5]=m[10]=m[15]=1.f;
            m[12]=(admitted&(1u<<face))?0.f:4.f;
        }
        const NorthlightPointShadow::FaceClip clip(matrices);
        const int light=0;
        const std::vector<size_t> owned;
        int lampSplits=0;
        WorldTriangles cache;cache.parallel=enableJobs;
        auto* world=&cache;
        @NEW@
        assert(cache.initialized==unsigned(withReplays));
    }
};
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
#include "actor_deformation.h"
#include "shader_constant_usage.h"
#include "quality_settings.h"
#include "frame_parity_clock.h"
#include <tuple>
#include <climits>
#include <unordered_map>
struct Order : Fixture {
    struct Replay {
        Bounds pointBounds;
        float cutoff=-1,bank[136]={3,1};const float* constants=bank;
        unsigned alphaMode=0,constantGroup=0,projectionKind=2,offset[4]{},stride[4]{},start=0,count=1;
        const void *originalShader=nullptr,*shader=nullptr,*decl=nullptr,*index=nullptr,*stream[4]{};
        int base=0;bool indexed=true;D3DPRIMITIVETYPE type=D3DPT_TRIANGLELIST;
        struct {unsigned paletteFirst=0,paletteSpan=0;} boundsWork;
        NorthlightShaderConstants::Usage constantUsage;
        const NorthlightActorDeformation::Program* program=nullptr;
    };
    std::vector<std::unique_ptr<Replay>> replays;
    NorthlightQuality::Settings quality;
    bool jobsOn()const{return enableJobs&&replayJobs_.started();}
    bool memoryPressure=false;
    struct {bool unsupported()const{return false;}} shadowPalette;
    struct {unsigned orderEligible=0,orderPackets=0;int64_t order=0;} pointCold;
    struct QpcClock {static int now(){return 0;}};
    // The GPU fixture exercises the actual page planner. Check its input
    // here and leave markers that the next capture must clear before planning.
    unsigned plans=0;
    void planPointSkinPages(){
        ++plans;
        for(auto& packet:pointReplayPalette){
            assert(!packet.skinPage&&!packet.skinPart);
            packet.skinPage=1;packet.skinPart=3;
        }
    }
    @ORDER@
};
static void checkOrder(){
    Order o;assert(o.replayJobs_.startWithWorkers(3));
    const bool fixed=NorthlightFrameParityClock::fixedProfileWork();
#ifdef NORTHLIGHT_REPLAY_STAND
    assert(fixed);
#endif
    NorthlightActorDeformation::Program program;
    program.kernel.evaluator=NorthlightActorDeformation::Kernel::SingleFirst;
    int resources[4]{};
    for(unsigned n:{1023u,1024u,1742u,4096u}){
        auto& r=o.replays;r.clear();
        for(unsigned i=0;i<n;++i){
            auto& p=*r.emplace_back(std::make_unique<Order::Replay>());
            p.base=int(i%9)-4;p.index=resources+2;p.stream[0]=resources+3;
            if(i%16==15)p.cutoff=.5f;
            if(i>=16&&(i%7==1||(i>=254&&i<=258))){
                p.program=&program;p.boundsWork.paletteSpan=1;p.base=0;
                p.constantUsage.booleans={};p.constantUsage.integers={};
            }
        }
        r[0]->base=2;r[1]->base=INT_MIN;r[2]->base=-1;r[3]->base=INT_MAX;r[4]->cutoff=0;
        r[5]->originalShader=resources+1;r[6]->originalShader=resources;
        r[7]->alphaMode=1;r[8]->pointBounds.valid=false;
        // The fractional cutoff at a nominal split stops sorting but inherits the preceding pose.
        r[253]->cutoff=r[259]->cutoff=1;r[255]->cutoff=-1;r[256]->cutoff=-.5f;r[258]->bank[124]=1;
        auto run=[&](bool enabled,bool pressure){
            o.enableJobs=enabled;o.memoryPressure=pressure;o.pointCold={};o.pointReplayOrderReady=false;
            o.plans=0;o.pointReplaySortKeys.clear();o.pointOrderReplays();o.pointOrderReplays();
            assert(o.plans==1&&o.pointReplayOrderReady&&o.pointCold.orderPackets==n);
            return o.replayJobs_.take().jobs;
        };
        assert(!run(false,false));
        const auto order=o.pointReplayOrder;const auto palette=o.pointReplayPalette;
        const auto keys=o.pointReplaySortKeys;const auto eligible=o.pointCold.orderEligible;
        assert(order[0]==1&&order[1]==2&&order[2]==0&&order[3]==3&&order[4]==4);
        assert(order[5]==(fixed?5u:6u)&&order[7]==7&&order[8]==8&&order[256]==256);
        assert(palette[257].pose==254&&palette[258].pose==258);
        for(bool pressure:{false,true}){
            assert(bool(run(true,pressure))==(!fixed&&!pressure&&n>=1024));
            assert(o.pointReplayOrder==order&&o.pointReplaySortKeys==keys&&o.pointCold.orderEligible==eligible);
            for(size_t i=0;i<n;++i){
                const auto& a=o.pointReplayPalette[i];const auto& b=palette[i];
                assert(a.span==b.span&&a.pose==b.pose&&a.geometry==b.geometry);
            }
        }
    }
}
#endif
int main(){
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    checkOrder();
#endif
    unsigned cases=0;
    for(unsigned faces=1;faces<64;++faces)for(unsigned mask=0;mask<64;++mask)for(bool replay:{false,true})for(unsigned policy=0;policy<3;++policy){
        Fixture now;now.policy=policy;now.add(true,false);now.add(true,true);
        now.add(false,true);now.add(false,false,true);now.newLoop(faces,replay,mask);
        unsigned expectedCulled=0;
        for(unsigned face=0;face<6;++face){std::vector<size_t> expected;
            if(replay&&(faces&(1u<<face))){if(mask&(1u<<face))expected.push_back(0);else ++expectedCulled;
                ++expectedCulled;expected.push_back(2);expected.push_back(3);}
            if(policy==1)std::reverse(expected.begin(),expected.end());
            assert(now.pointReplayCandidates[face]==expected);
        }
        const unsigned unbounded=replay?unsigned(__builtin_popcount(faces)):0;
        assert(now.pointWork.unboundedRigid==unbounded&&now.pointWork.unboundedSkinned==unbounded);
        assert(now.pointOrderCalls==unsigned(replay));
        assert(now.pointCulled==expectedCulled);++cases;
    }
    Fixture disabled;disabled.policy=1;disabled.replays.push_back(nullptr);disabled.newLoop(63,false);assert(!disabled.pointOrderCalls);
#ifdef _WIN32
    assert(!disabled.pointRigidClusters.ready&&!disabled.refinements);
    Fixture precise;
    precise.policy=1;
    for(size_t i=0;i<64;++i)precise.add(true,false,i==17);
    precise.narrowed=precise.replays[17].get();
    precise.pointRigidClusters.partial=30;precise.pointRigidClusters.empty=61;
    for(unsigned faces:{63u,35u}){
        precise.newLoop(faces,true);
        assert(precise.refinements==64&&precise.replays[17]->pointBounds.low[0]==0.f);
        unsigned omitted=0;
        for(unsigned f=0;f<6;++f){
            std::vector<size_t> expected;
            if(faces&(1u<<f))for(size_t n=64;n--;){
                if(n==17||n==61||(n==30&&f%2))++omitted;
                else expected.push_back(n);
            }
            assert(precise.pointReplayCandidates[f]==expected);
        }
        assert(precise.pointCulled==omitted);
    }
    precise.pointReplayCasters.invalidate();
    precise.narrowed=nullptr;precise.newLoop(63,true);
    assert(precise.refinements==128&&precise.pointCulled==9);
#endif
    Fixture lamp;
    lamp.add(true,false);lamp.add(true,false);lamp.excludedLampReplay=0;
    lamp.newLoop(63,true);
    for(const auto& face:lamp.pointReplayCandidates)assert(face==std::vector<size_t>{1});
    Fixture grouped;
    for(unsigned i=0;i<64;++i){
        grouped.add(true,false);
        auto& b=grouped.replays.back()->pointBounds;
        b.low[0]=b.high[0]=float(i/16)*10.f;
    }
    grouped.newLoop(63,true);
#ifdef _WIN32
    assert(grouped.prepared==16);
#endif
    for(const auto& face:grouped.pointReplayCandidates){
        assert(face.size()==16);
        for(size_t i=0;i<face.size();++i)assert(face[i]==i);
    }
    assert(grouped.pointCulled==48*6);
    grouped.newLoop(63,true,0);
    assert(grouped.pointCulled==64*6);
    grouped.pointReplayCasters.invalidate();
    for(auto& replay:grouped.replays)replay->pointBounds.low[0]=replay->pointBounds.high[0]=20.f;
    grouped.newLoop(63,true);
    assert(grouped.pointCulled==64*6);

#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    for(unsigned count:{512u,1024u,2047u,2048u,2049u,4096u,4097u}){
        Fixture batch;
        batch.policy=1;
        batch.excludedLampReplay=41;
        for(unsigned n=0;n<count;++n)batch.add(n%13!=0,n%7==0,n%2!=0);
        batch.enableJobs=true;
        batch.newLoop(63,true,37);
        assert(batch.replayJobs_.take().jobs==0); // stopped
        assert(batch.replayJobs_.start(7));
        for(unsigned faces:{3u,63u}){
            batch.enableJobs=false;
            batch.newLoop(faces,true,37);
            assert(batch.replayJobs_.take().jobs==0);
            const auto reference=batch.pointReplayCandidates;
            const auto work=batch.pointWork;
            const auto culled=batch.pointCulled;
            batch.enableJobs=true;
            batch.newLoop(faces,true,37);
            assert((batch.replayJobs_.take().jobs!=0)==(faces==63&&count>=2048&&count<=4096));
            assert(batch.pointReplayCandidates==reference&&batch.pointCulled==culled);
            assert(batch.pointWork.unboundedSkinned==work.unboundedSkinned&&batch.pointWork.unboundedRigid==work.unboundedRigid);
        }
        batch.newLoop(63,true,0);
        assert(batch.replayJobs_.take().jobs==0); // fully rejected
    }
#endif
    std::printf("POINT_REPLAY_ADMISSION_PASS cases=%u allGeometry=1 invalidBounds=failOpen actorOffNoReads=1 permutedOrder=1 staleOrderFallback=1\n",cases);
}
'''.replace('@NEW@', current).replace('@ORDER@', order)
out=fp.output_dir()/'point-replay-admission'
out.mkdir(parents=True,exist_ok=True)
cpp = out/'admission.cpp'
cpp.write_text(harness, encoding='utf-8', newline='\n')
targets = [('x86', False), ('x86', True), ('x86_64', False), ('x86_64', True)] if os.name == 'nt' else [(None, False)]
for arch, fixed in targets:
    exe = out/(f'admission-{arch}.exe' if arch else 'admission')
    compiler = [str(fp.zig()), 'c++', '-target', arch + '-windows-gnu'] if arch else ['clang++']
    flags = ['-DNORTHLIGHT_REPLAY_STAND=1'] if fixed else []
    subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
                    *flags, *fp.test_include_flags(), str(cpp), '-o', str(exe)], env=fp.zig_env(), check=True)
    env = dict(os.environ, NORTHLIGHT_RETRACE_PROFILE_FIXED_WORK=str(int(fixed)))
    print(subprocess.check_output([str(exe)], text=True, env=env), end='')
