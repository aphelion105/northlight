#include "point_light_shadow.h"
#include "point_shadow_spans.h"
#include "wmo_lamp_shadow.h"
#include "local_light_selection.h"
#include "quality_settings.h"
#include "settings_schema.h"
#include "gpu_budget.h"
#include <set>
#include <cassert>
#include <iostream>
// Stormwind Keep, x86 D3D9. The stored glass and the submitted draw disagree
// by up to four float steps on X while the camera turns past a static lamp.
static void placedLampCameraTurn(){
    using NorthlightWmoLampShadow::matching;
    using Triangles=std::vector<std::array<NorthlightGI::Vec3,3>>;
    const float x=-8486.756f,y=390.369f,z=126.805f;
    const Triangles shell={{{{x,y,z},{x,y+1,z},{x,y,z+1}}}};
    for(int steps:{0,-3,1,-4,2,4,0}){
        auto replay=shell;
        for(auto& p:replay[0]){p.x+=float(steps)/1024.f;p.y+=.0004f;}
        std::swap(replay[0][1],replay[0][2]);
        auto frame=replay[0];
        for(auto& p:frame)p.y+=.004f; // A nearby caster on the precise axis.
        replay.push_back(frame);
        assert((matching(shell,replay,true)==std::vector<bool>{true,false}));
        if(std::abs(steps)>2)assert(!matching(shell,replay,false).at(0)); // Bind pose.
        replay.push_back(replay[0]);
        assert(matching(shell,replay,true).empty()); // Ambiguous ownership.
    }
    auto moved=shell;
    moved[0][1].x+=4.f/1024.f; // Deformed, not common round-off.
    assert(!matching(shell,moved,true).at(0));
    for(auto& p:moved[0])p.x=x+.01f;
    assert(!matching(shell,moved,true).at(0));
}
static void sharedLampOwnership(){
    using namespace NorthlightPointShadow;
    using Part=std::pair<size_t,size_t>;
    EmitterIndex<Part> placements;
    placements.add(42,{7,2});placements.add(0,{7,1});placements.add(99,{7,3});
    placements.add(42,{6,2});placements.add(42,{7,4});placements.seal();
    const auto lamp=placements.find(42);
    assert(lamp.contains({6,2})&&lamp.contains({7,2})&&lamp.contains({7,4}));
    assert(!lamp.contains({7,3})&&!lamp.contains({8,2})&&!placements.find(0).contains({7,1}));
    assert(placements.find(99).contains({7,3})&&!placements.find(100).contains({7,3}));
    // Compare replay triangle runs and packed vertex runs with an independent
    // per-triangle oracle, including consecutive and split emitter ranges.
    struct Span{uint32_t first,count;};
    std::vector<Span> replay,packed;
    for(unsigned mask=0;mask<256;++mask){
        EmitterIndex<size_t> materials;
        CasterBlocks blocks;
        for(unsigned i=0;i<8;++i){
            const auto owner=mask&(1u<<i)?42:99;
            materials.add(owner,i);blocks.tagEmitter(owner,i*3);
        }
        materials.seal();
        const auto owned=materials.find(42);
        std::array<bool,8> excluded{};
        for(unsigned i=0;i<8;++i)excluded[i]=owned.contains(i);
        casterRuns(excluded,replay);
        const bool subtracted=blocks.excludeEmitter(42,24,static_cast<const Span*>(nullptr),0,packed);
        assert(subtracted==bool(mask));
        if(!subtracted)packed={{0,24}};
        assert(packed.size()==replay.size());
        unsigned kept=0;
        for(size_t i=0;i<replay.size();++i){
            const auto r=replay[i];
            assert(3*r.first==packed[i].first&&3*r.count==packed[i].count&&r.count&&r.first+r.count<=8);
            for(unsigned n=r.first;n<r.first+r.count;++n)kept|=1u<<n;
        }
        assert(kept==(mask^255));
    }
}
static void packedLampShadow(){
    using namespace NorthlightPointShadow;
    struct Span {uint32_t first,count;};
    CasterBlocks blocks;
    blocks.tagEmitter(42,0);
    blocks.tagEmitter(42,3);
    blocks.tagEmitter(71,6);
    blocks.tagEmitter(42,12);
    std::vector<Span> result;
    const Span* all=nullptr;
    assert(!blocks.excludeEmitter(0,18,all,0,result));
    assert(!blocks.excludeEmitter(99,18,all,0,result));
    assert(blocks.excludeEmitter(42,18,all,0,result));
    assert(result.size()==2&&result[0].first==6&&result[0].count==6&&result[1].first==15);
    Span face[]={{0,3},{6,3},{12,6}};
    assert(blocks.excludeEmitter(42,18,face,3,result));
    assert(result.size()==2&&result[0].first==6&&result[0].count==3&&result[1].first==15);
    assert(blocks.excludeEmitter(42,18,face,1,result)&&result.empty());
    assert(blocks.excludeEmitter(71,18,face,3,result)&&result.size()==2&&result.back().count==6);
}

int main(){
    sharedLampOwnership();
    packedLampShadow();
    placedLampCameraTurn();
    using namespace NorthlightLocalLights;
    std::array<Light,7> lights{};float camera[3]={};
    for(unsigned i=0;i<lights.size();++i){auto& l=lights[i];l={{float(i),0,2},{1,.4f,.1f},1,12,100+i,3,CastShadow};assert(valid(l));}
    lights[4].flags=0;lights[4].diffuse[0]=100; // Diffuse glow must not displace a torch.
    lights[5].kind=2;lights[5].flags=0;lights[5].diffuse[0]=100; // Unclassified equipment/particle observation.
    lights[6].diffuse[0]=lights[6].diffuse[1]=lights[6].diffuse[2]=.0001f;
    const auto two=NorthlightPointShadow::selectMany(lights.data(),lights.size(),camera,2);
    assert(two.count==2&&two.index[0]==0&&two.index[1]==1);
    const auto four=NorthlightPointShadow::selectMany(lights.data(),lights.size(),camera,4);
    assert(four.count==4);for(unsigned i=0;i<4;++i)assert(four.index[i]==int(i));
    assert(NorthlightPointShadow::selectMany(lights.data(),lights.size(),camera,100).count==4);
    assert(!NorthlightPointShadow::selectMany(lights.data(),lights.size(),camera,0).count);
    assert(!NorthlightPointShadow::selectMany(nullptr,7,camera,2).count);
    auto invalid=lights[0];invalid.flags|=32;assert(!valid(invalid));invalid.flags=CastShadow|Baked;assert(!valid(invalid));
    auto glass=lights[0];glass.flags|=GlassEmitter;assert(valid(glass));
    glass.kind=2;assert(!valid(glass));glass.kind=3;glass.flags=GlassEmitter;assert(!valid(glass));
    std::vector<Light> fixed(lights.begin(),lights.begin()+4);
    NorthlightLocalLightSelection::Tracker tracker;
    auto selected=tracker.update(fixed,camera,32,.1f,false);
    assert(selected.count==4);
    for(unsigned i=0;i<selected.count;++i){assert(selected.sources[i].sourceId==fixed[i].sourceId);assert(selected.sources[i].flags==CastShadow);
        for(unsigned k=0;k<3;++k)assert(selected.sources[i].diffuse[k]==selected.color[i][k]);}
    fixed.erase(fixed.begin());selected=tracker.update(fixed,camera,32,.1f,true);
    assert(selected.count==4);for(unsigned i=0;i<4;++i)for(unsigned k=0;k<3;++k)assert(selected.sources[i].diffuse[k]==selected.color[i][k]);
    NorthlightPointShadow::RefreshSchedule a,b;a.commit(100,lights[0],1);b.commit(100,lights[1],1);
    auto moved=lights[0];moved.position[0]+=.1f;
    assert(a.due(101,moved,1,300,false));assert(!b.due(101,lights[1],1,300,false));a.invalidate();assert(b.usable);
    const auto defaults=NorthlightQuality::Settings{};assert(defaults.pointShadows==1&&defaults.pointShadowLimit==64);
    using NorthlightQuality::Preset;
    assert(NorthlightQuality::preset(Preset::Quality).pointShadowLimit==64);
    assert(NorthlightQuality::preset(Preset::Balanced).pointShadowLimit==40);
    assert(NorthlightQuality::preset(Preset::Performance).pointShadowLimit==16);
    std::istringstream input("[Quality]\nPointShadowLimit=16\n");std::vector<std::string> problems;
    auto config=NorthlightQuality::load(&input,nullptr,problems);assert(problems.empty()&&config.pointShadowLimit==16);
    assert(NorthlightSettings::liveQuality("PointShadowLimit")&&NorthlightSettings::liveQuality("PointShadows"));
    assert(NorthlightSettings::liveQualityUpdate(defaults,config).pointShadowLimit==16);
    static_assert(NorthlightPointShadow::MaxLights==128);
    static_assert(NorthlightLocalLightSelection::Capacity>=NorthlightPointShadow::MaxLights);
    std::vector<Light> many;
    for(unsigned i=0;i<128;++i)many.push_back({{float(i%16)*.1f,float(i/16)*.1f,2},{1,.4f,.1f},1,12,1000+i,3,CastShadow});
    for(unsigned pool:{4u,32u,128u})for(unsigned limit:{4u,8u,16u,32u,64u,128u}){
        auto quality=defaults;quality.localLightLimit=pool;quality.pointShadowLimit=limit;const auto expected=std::min(pool,limit);
        std::vector<Light> scene(many.begin(),many.begin()+limit);
        NorthlightLocalLightSelection::Tracker t;auto selection=t.update(scene,camera,pool,0,false);
        assert(selection.count==expected);
        const auto picks=NorthlightPointShadow::selectMany(selection.sources.data(),selection.count,camera,NorthlightQuality::localShadowLimit(quality));
        // A saturated illumination selection also fades its budget edge.
        // Very dim outgoing sources are intentionally ineligible for maps.
        assert(picks.count<=expected);if(pool>=limit)assert(picks.count==expected);std::set<uint64_t> ids;
        for(unsigned i=0;i<picks.count;++i)assert(ids.insert(selection.sources[picks.index[i]].sourceId).second);
        unsigned direct=0,fog=0;
        for(unsigned i=0;i<selection.count;i+=8)direct+=selection.batch<8>(i).count;
        for(unsigned i=0;i<selection.count;i+=4)fog+=selection.batch<4>(i).count;
        assert(direct==selection.count&&fog==selection.count);
    }
    assert(NorthlightPointShadow::selectMany(many.data(),many.size(),camera,999).count==128);
    auto full=tracker.update(many,camera,128,0,false);assert(full.count==128);
    auto changed=many;for(unsigned i=0;i<8;++i)changed[i].sourceId+=1000;
    auto fading=tracker.update(changed,camera,128,.1f,true);assert(fading.count==136);
    auto small=defaults;small.localLightLimit=8;small.pointShadowLimit=128;
    const auto reducing=tracker.update(changed,camera,8,.01f,true);assert(reducing.count>8);
    assert(NorthlightPointShadow::selectMany(reducing.sources.data(),reducing.count,camera,NorthlightQuality::localShadowLimit(small)).count<=8);
    unsigned batched=0;for(unsigned i=0;i<fading.count;i+=8)batched+=fading.batch<8>(i).count;assert(batched==136);
    assert(NorthlightPointShadow::selectMany(fading.sources.data(),fading.count,camera,128).count==128);
    tracker.update(many,camera,128,0,false);
    std::array<uint64_t,128> previous{};for(unsigned i=0;i<128;++i)previous[i]=many[i].sourceId;
    auto reordered=many;std::reverse(reordered.begin(),reordered.end());
    auto pa=NorthlightPointShadow::selectMany(many.data(),many.size(),camera,128,previous);
    auto pb=NorthlightPointShadow::selectMany(reordered.data(),reordered.size(),camera,128,previous);
    for(unsigned i=0;i<128;++i)assert(many[pa.index[i]].sourceId==reordered[pb.index[i]].sourceId);
    auto shrinking=tracker.update(many,camera,4,.01f,true);assert(shrinking.count<=4+NorthlightLocalLightSelection::Spare);
    for(unsigned i=0;i<50;++i)shrinking=tracker.update(many,camera,4,.1f,true);
    assert(shrinking.count<=4);assert(tracker.update(many,camera,128,0,false).count==128);
    for(unsigned limit:{1u,4u,6u,15u,16u,30u,32u,64u,128u}){
        problems.clear();std::istringstream in("[Quality]\nPointShadowLimit="+std::to_string(limit)+"\nLocalLightLimit=128\n");
        config=NorthlightQuality::load(&in,nullptr,problems);assert(problems.empty()&&config.pointShadowLimit==limit&&config.localLightLimit==128);
        assert(NorthlightSettings::liveQualityUpdate(defaults,config).pointShadowLimit==limit);
    }
    for(unsigned invalidLimit:{0u,129u}){
        problems.clear();std::istringstream in("[Quality]\nPointShadowLimit="+std::to_string(invalidLimit)+"\n");
        config=NorthlightQuality::load(&in,nullptr,problems);assert(!problems.empty()&&config.pointShadowLimit==64);
    }
    std::cout<<"Local shadows: classification, 4..128 selection at all GPU budget levels, batches, shrink/grow, ordering, source fades, independent refresh and live settings passed\n";
}
