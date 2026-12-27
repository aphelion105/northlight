#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Windows SAH geometry worker budget, tree identity and actual allocation sizes."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()/'bvh-geometry-lanes'
out.mkdir(parents=True, exist_ok=True)

def once(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)

# Instrument only the isolated test copy. Count successful C++ allocations
# and actual geometry blocks, not the conservative admission estimates.
for header in fp.src('world_gi.h').parent.glob('*.h'):
    text = header.read_text()
    if header.name == 'world_gi.h':
        text = once(text, 'friend class LocalSceneCache;', 'friend class LocalSceneCache; friend struct LaneOracle;')
    if header.name == 'adaptive_geometry_array.h':
        text = once(text, 'GeometryBlock<T> owner(data);', 'recordBlock(sizeof(T)*count);GeometryBlock<T> owner(data);')
    (out/header.name).write_bytes(text.encode())
source = once(fp.src('world_gi.cpp').read_text(), 'batch->build(work,lanes,box);',
              'observedLanes=lanes;batch->build(work,lanes,box);')
source = once(source, 'root_=merge(merge,0);', 'actorLanes=lanes;root_=merge(merge,0);')
fixture = (fp.TESTS/'bvh_build_scratch.cpp').read_text()
scene = fixture[fixture.index('static WorldScene synthetic('):fixture.index('static WorldScene real(')]
prefix = r'''
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <new>
static unsigned observedLanes, actorLanes, sizes[1024];
static std::atomic<size_t> denyBytes{0};
static std::atomic<unsigned> used{0};
static std::atomic<bool> counting{false};
static void recordBlock(size_t n){
    if(counting){const unsigned i=used++;assert(i<1024);sizes[i]=n;}
}
void* operator new(size_t n){
    if(n&&n==denyBytes){denyBytes=0;throw std::bad_alloc();}
    if(void* p=std::malloc(n?n:1)){recordBlock(n);return p;}
    throw std::bad_alloc();
}
void* operator new[](size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,size_t)noexcept{std::free(p);}
void operator delete[](void* p,size_t)noexcept{std::free(p);}
'''
body = r'''
#include "replay_worker_budget.h"
#include <thread>
using namespace NorthlightGI;
using namespace NorthlightJobs;
namespace NorthlightGI {
struct LaneOracle {
    static constexpr size_t batch=sizeof(BVH::SahBatch);
    static_assert(sizeof(void*)!=4||batch<=2678740,"Win32 plan exceeds the previous eight-slice scratch budget");
    static void same(const BVH& a,const BVH& b){
        assert(a.root_==b.root_&&!memcmp(&a.rootLow_,&b.rootLow_,sizeof(Vec3))&&!memcmp(&a.rootHigh_,&b.rootHigh_,sizeof(Vec3)));
        assert(a.order_.size()==b.order_.size()&&a.pairs_.size()==b.pairs_.size());
        for(size_t i=0;i<a.order_.size();++i)assert(a.order_[i]==b.order_[i]);
        for(size_t i=0;i<a.pairs_.size();++i)assert(!memcmp(&a.pairs_[i],&b.pairs_[i],sizeof(BVH::Pair)));
        for(unsigned i=0;i<256;++i){
            const auto o=a.scene().vertices[(1579*i)%a.scene().vertices.size()].position+Vec3(0,0,2);
            const Vec3 d={.01f,.02f,-1};
            const auto x=a.trace(o,d),y=b.trace(o,d);
            assert(x.hit==y.hit&&x.triangle==y.triangle&&!memcmp(&x.distance,&y.distance,sizeof(float)));
            assert(a.occluded(o,d,10.f)==b.occluded(o,d,10.f));
        }
    }
};
}
''' + scene + r'''
static BVH build(bool paged,unsigned budget){
    auto s=synthetic(4);
    // Outliers force the dense plan past the old eleven-level cutoff.
    for(unsigned i=0;i<20;++i)for(unsigned j=0;j<3;++j)s.vertices[3*i+j].position.z+=std::ldexp(512.f,int(i));
    if(paged){s.vertices.chunks(nullptr);s.triangles.chunks(nullptr);}
    GeometrySahScope scope(budget);
    BVH b;std::string error;
    AllocationAdmission admit=[&](uint64_t n){return budget||n!=LaneOracle::batch;};
    used=0;observedLanes=0;counting=true;
    const bool ok=b.build(std::move(s),error,true,admit);
    counting=false;
    assert(ok&&observedLanes==budget);
    if(budget){
        assert(std::count(sizes,sizes+used.load(),LaneOracle::batch)==1);
        if(paged){
            constexpr auto block=AdaptiveGeometryArray<uint32_t>::blockSize()*sizeof(uint32_t);
            assert(std::count(sizes,sizes+used.load(),block)>(sizeof(void*)==4?50:5));
        }
    }
    return b;
}
static void actorTrees(){
    auto input=synthetic(0);
    const auto duplicate=input.triangles;
    input.triangles.insert(input.triangles.end(),duplicate.begin(),duplicate.end());
    std::string error;BVH serial;
    assert(serial.build(WorldScene(input),error));
    for(unsigned lanes:{1u,2u,3u,4u}){
        SolvePool pool(lanes-1,[]{_mm_setcsr((_mm_getcsr()&~0x6000u)|0x2000u);});
        BVH tree;actorLanes=observedLanes=0;
        assert(tree.buildActor(WorldScene(input),error,true,&pool));
        assert(actorLanes==(lanes>1?lanes:0)&&!observedLanes);
        LaneOracle::same(serial,tree);assert(tree.ownBytes()<=serial.ownBytes());
        if(lanes==4){
            actorLanes=0;denyBytes=input.triangles.size()*24; // Optional triangle bounds.
            assert(tree.buildActor(WorldScene(input),error,true,&pool));
            assert(!denyBytes&&!actorLanes&&!observedLanes);LaneOracle::same(serial,tree);
        }
    }
}
int main(){
    actorTrees();
    assert(!makeSolvePool(0)&&!makeSolvePool(1));
    auto active=makeSolvePool(3);
    assert(active&&active->helpers()==2);
    using namespace NorthlightQuality;
    using NorthlightJobs::geometryBuildLanes;
    const auto q=preset(Preset::Quality);
    const auto narrowLanes=geometryBuildLanes(q,{16,8}),wideLanes=geometryBuildLanes(q,{32,16});
    assert(narrowLanes==8&&wideLanes==12&&!geometryBuildLanes(q,{32,0})&&!geometryBuildLanes(q,{16,7}));
    assert(!geometryBuildLanes(preset(Preset::Performance),{32,16}));
    auto off=q;off.replayJobs=0;assert(!geometryBuildLanes(off,{32,16}));
    off=q;off.gi=0;assert(!geometryBuildLanes(off,{32,16}));
    std::istringstream ini("[Quality]\nGIThreads=1\n");std::vector<std::string> errors;
    assert(!geometryBuildLanes(load(&ini,nullptr,errors),{32,16})&&errors.empty());
    {
        GeometrySahScope outer(narrowLanes);
        try{GeometrySahScope nested(wideLanes);throw 0;}catch(int){}
        assert(geometrySahLanes==narrowLanes);
        std::thread worker([&]{assert(!geometrySahLanes);GeometrySahScope inner(wideLanes);assert(geometrySahLanes==wideLanes);});
        worker.join();assert(geometrySahLanes==narrowLanes);
    }
    assert(!geometrySahLanes);
#if defined(__i386__)
    NorthlightEngine::mode=NorthlightEngine::Mode::Accelerated;
#endif
    const auto serial=build(false,0);
    for(bool paged:{false,true}){
        std::vector<unsigned> original;
        size_t retained=0;
        for(auto lanes:{narrowLanes,wideLanes}){
            const auto tree=build(paged,lanes);
            assert(!geometrySahLanes);LaneOracle::same(serial,tree);
            std::vector<unsigned> blocks(sizes,sizes+used.load());
            std::sort(blocks.begin(),blocks.end());
            if(lanes==narrowLanes){original=blocks;retained=tree.ownBytes();}
            else assert(blocks==original&&tree.ownBytes()==retained);
        }
    }
    std::puts("PASS Windows SAH serial/8/12: exact trees, ray queries, allocations, topology and worker scope");
}
'''
unit = out/'lane_oracle.cpp'
unit.write_bytes((prefix+source+'\n'+body).encode())
for arch in ('x86', 'x86_64'):
    exe = out/f'lane_oracle_{arch}.exe'
    fp.build_fixture([fp.zig(), 'c++', '-target', f'{arch}-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
                      *fp.test_include_flags(), unit, '-o', exe], timeout=180)
    subprocess.run([exe], check=True, timeout=60)
