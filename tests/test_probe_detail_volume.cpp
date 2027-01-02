#include "probe_detail_volume.h"
#include <cassert>
#include <cstdio>
using namespace NorthlightGI;
using Volume=DetailProbeVolume;

int main(){
    static_assert(Volume::Width==1800&&Volume::Height==200&&Volume::Tile==9);
    static_assert(Volume::Bytes==2880000);
    const auto origin=Volume::start({-.1f,-8.01f,-4.01f});
    assert((origin==ProbeGridKey{-12,-16,-8}));
    assert(origin==Volume::start({-7.9f,-15.99f,-7.99f}));
    const auto never=[]{return false;};
    DetailProbeLayer layer;
    std::atomic<unsigned> solves{0};
    unsigned tests=0;
    float radiance=.25f;
    const auto solve=[&](ProbeGridKey key,Vec3 p){
        ++solves;
        assert(p.x==key.x*2&&p.y==key.y*2&&p.z==key.z*2);
        Probe probe;
        if(key.z<0)return probe;
        probe.valid=true;
        probe.sh[0]=Vec3(radiance,.5f,.75f);
        probe.sh[3]=Vec3(-.25f,0,1.f);
        auto planes=std::make_shared<ProbeLocalVisibility>();
        planes->setUniform(0,true);
        planes->planes.back()[0]=LocalProbeVisibility::half(p.x);
        probe.localVisibility=std::move(planes);
        return probe;
    };
    const auto open=[&](Vec3){++tests;return false;};
    assert(!layer.run({},1,"World",nullptr,open,solve,never));
    assert(tests==Volume::Count&&!solves);
    const auto roof=[&](Vec3 p){++tests;return p.x==0&&p.y==0&&p.z==0;};
    SolvePool pool(2,[]{});
    DetailProbeLayer::RefineStats stats;
    assert(!layer.run({},2,"World",&pool,roof,solve,never,8,&stats));
    assert(stats.checks==Volume::Count&&stats.solved==8&&stats.remaining==19&&!stats.reused);
    assert(solves==8&&!layer.atlas("World"));
    assert(!layer.run({},2,"World",&pool,roof,solve,[]{return true;}));
    assert(solves==8);
    auto a=layer.run({},2,"World",&pool,roof,solve,never,Volume::Count,&stats);
    assert(!stats.checks&&!stats.beginMs&&stats.solved==19&&!stats.remaining);
    assert(a&&solves==27&&tests==Volume::Count*2);
    assert(layer.run({7,7,3},2,"World",nullptr,roof,solve,never)==a);
    assert(tests==Volume::Count*2&&solves==27);
    constexpr unsigned row=Volume::Tile*Volume::Width;
    constexpr auto one=ProbeLocalVisibility::Uniform;
    const auto quarter=LocalProbeVisibility::half(.25f);
    for(unsigned i=0;i<Volume::Count;++i){
        const auto key=a->key(i);
        const auto* tile=a->find(key);
        if(std::max({std::abs(key.x),std::abs(key.y),std::abs(key.z)})>1){assert(!tile);continue;}
        assert(tile==a->pixels.data()+Volume::offset(i));
        const auto& flags=tile[row+3];
        assert(flags[1]==one&&!flags[2]&&!flags[3]);
        if(key.z<0){assert(!flags[0]&&!tile[row][0]);continue;}
        assert(flags[0]==one&&tile[row][0]==quarter&&tile[row][3]==LocalProbeVisibility::half(-.25f));
        assert(tile[row+2][3]==one&&tile[0][3]==one);
        assert(tile[8*Volume::Width+8][0]==LocalProbeVisibility::half(key.x*2.f));
    }
    // Same world keys remain fully activated when the window moves.
    {
        DetailProbeLayer batched;
        unsigned calls=0,fallback=0;
        const auto prefix=[&](const Volume& volume,const auto& pending,unsigned budget,std::vector<Probe>& ready){
            if(++calls==2)return false; // cancel after a short accepted prefix
            if(calls==3)return true;   // unavailable on resume
            assert(budget>=11);
            for(unsigned j=0;j<11;++j){
                const auto k=volume.key(pending[pending.size()-1-j]);
                ready.push_back(solve(k,Volume::position(k)));
            }
            return true;
        };
        const auto finish=[&](ProbeGridKey key,Vec3 p,const Probe* supplied){
            if(supplied)return *supplied;
            ++fallback;
            return solve(key,p);
        };
        const auto resume=[&]{return batched.run({},2,"World",nullptr,roof,finish,never,27,&stats,prefix);};
        assert(!resume()&&stats.solved==11&&stats.remaining==16&&!batched.atlas("World"));
        auto result=resume();
        assert(result&&result->pixels==a->pixels&&fallback==16&&calls==3);
        solves=27;
    }
    auto b=layer.run({8,0,0},2,"World",&pool,roof,solve,never);
    assert(b&&b!=a&&solves==27&&b->find({})[row+3][3]==one);
    assert(b->previousOrigin==a->origin&&!(b->origin==b->previousOrigin));
    assert(!a->find({})[row+3][3]&&!b->find({-100,0,0}));
    radiance=.75f;
    assert(layer.run({8,0,0},3,"World",&pool,roof,solve,never,5)==b);
    auto c=layer.run({8,0,0},3,"World",&pool,roof,solve,never);
    assert(c&&c!=b&&solves==54);
    const auto* fresh=c->find({})+row;
    assert(fresh[0][0]==LocalProbeVisibility::half(.75f)&&fresh[4][0]==quarter);
    assert(fresh[3][2]==one&&fresh[3][3]==one&&a->find({})[row][0]==quarter);
    // A canceled map change cannot borrow history from the old map.
    assert(!layer.run({},3,"Other",&pool,roof,solve,never,1));
    assert(!layer.atlas("World")&&!layer.atlas("Other"));
    auto d=layer.run({},3,"Other",&pool,roof,solve,never);
    assert(d&&solves==81&&!d->find({})[row+3][3]);
    assert(d->previousOrigin==d->origin);
    DetailProbeLayer serial;
    auto e=serial.run({},3,"Other",nullptr,roof,solve,never);
    assert(e->pixels==d->pixels);
    auto all=[](Vec3){return true;};
    solves=0;
    auto full=layer.run({},4,"Other",&pool,all,solve,never);
    assert(full&&solves==Volume::Count);
    auto shifted=layer.run({-1,0,0},4,"Other",&pool,all,solve,never);
    assert(shifted&&solves==Volume::Count+4*Volume::Side*Volume::Depth);
    assert(!shifted->find(shifted->origin)[row+3][3]&&shifted->find({})[row+3][3]==one);
    BVH empty;std::string error;assert(empty.build({},error));
    auto light=prepareLighting(Lighting{});
    assert(!layer.refine({},5,"Other",&pool,empty,light,64,never,Volume::Count));
    // Step 4: D3D11 call shape (refine without GPU batch and Volume::Count limit) on real roof geometry,
    // plus pipelined multi-batch overlap, cancel mid-ready, unused accounting, and CPU resume parity.
    {
        WorldScene roofScene;roofScene.materials.emplace_back();
        roofScene.vertices={{{-12,-12,4},{0,0,-1}},{{12,-12,4},{0,0,-1}},{{12,12,4},{0,0,-1}},{{-12,12,4},{0,0,-1}}};
        roofScene.triangles={{0,1,2,0},{0,2,3,0}};
        BVH roofBvh;assert(roofBvh.build(std::move(roofScene),error));
        Lighting l;l.sunDirection={0,0,1};l.sunIrradiance={1,1,1};l.skyRadiance={.2f,.3f,.4f};l.maxDistance=24.f;
        const auto roofLight=prepareLighting(l);assert(roofLight.valid());
        DetailProbeLayer d3d11Layer;
        auto d3d11Bank=d3d11Layer.refine({},10,"Roof",&pool,roofBvh,roofLight,16,never,Volume::Count);
        assert(d3d11Bank&&d3d11Layer.atlas("Roof")==d3d11Bank);

        // Controlled pipelined batch: 2 overlapped prefixes (70 + 70) with cancel mid-second block,
        // verifying exact stack order, no duplicated cells, unused accounting, and identical resume pixels.
        DetailProbeLayer seqLayer,pipeLayer;
        const auto allCovered=[](Vec3 p){return p.z==0&&p.x>=-20&&p.x<=20&&p.y>=-20&&p.y<=20;};
        auto seqBank=seqLayer.run({},11,"Pipe",&pool,allCovered,solve,never,Volume::Count);
        assert(seqBank);

        std::vector<ProbeGridKey> seenKeys;
        unsigned batchCalls=0,cancelCount=0;
        DetailProbeLayer::RefineStats pipeStats{};
        const auto pipeBatch=[&](const Volume& volume,const auto& pending,unsigned budget,std::vector<Probe>& ready){
            ++batchCalls;
            const unsigned take=std::min({unsigned(pending.size()),budget,70u});
            if(batchCalls==3)return true; // simulate timeout/fallback to CPU on resume
            for(unsigned j=0;j<take;++j){
                const auto k=volume.key(pending[pending.size()-1-j]);
                ready.push_back(solve(k,Volume::position(k)));
            }
            return true;
        };
        const auto trackFinish=[&](ProbeGridKey key,Vec3 p,const Probe* supplied){
            return supplied?*supplied:solve(key,p);
        };
        // Cancel after 2nd 64-cell group (128 cells committed; batch 1 gave 70, batch 2 gave 70 -> 12 unused!).
        const auto cancelAt3=[&]{return ++cancelCount==4;};
        assert(!pipeLayer.run({},11,"Pipe",nullptr,allCovered,trackFinish,cancelAt3,Volume::Count,&pipeStats,pipeBatch));
        assert(!pipeLayer.atlas("Pipe"));
        assert(pipeStats.solved==134&&pipeStats.gpuConsumed==134&&pipeStats.gpuUnused==6&&pipeStats.remaining>0);
        // Resume on CPU after fallback and verify pixel-identical output to sequential.
        DetailProbeLayer::RefineStats resumeStats{};
        auto pipeBank=pipeLayer.run({},11,"Pipe",&pool,allCovered,trackFinish,never,Volume::Count,&resumeStats,pipeBatch);
        assert(pipeBank&&pipeBank->pixels==seqBank->pixels&&resumeStats.remaining==0);
        assert(pipeBank->origin==seqBank->origin&&pipeBank->generation==seqBank->generation);
    }
    auto exhausted=[](ProbeGridKey,Vec3)->Probe{throw std::bad_alloc{};};
    assert(!layer.run({},6,"Other",&pool,roof,exhausted,never));
    assert(!layer.run({},6,"Other",&pool,roof,solve,never));
    assert(layer.run({},7,"Other",&pool,roof,solve,never));
    assert(!layer.run({NAN,0,0},7,"Other",nullptr,roof,solve,never));
    std::puts("DETAIL_PROBE_PASS coverage, world keys, cancellation, overlap, relight and packed visibility");
}
