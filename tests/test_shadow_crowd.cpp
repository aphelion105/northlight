#include <atomic>
#include <chrono>
#include <cstdint>
struct CrowdClock {
    using duration=std::chrono::nanoseconds;
    using time_point=std::chrono::time_point<CrowdClock,duration>;
    static inline std::atomic<int64_t> ticks{0},step{0};
    static time_point now(){return time_point(duration(ticks.fetch_add(step.load())));}
};
#define NORTHLIGHT_REPLAY_BOUNDS_CLOCK CrowdClock
#include "replay_bounds_job.h"
#include "crowd_camera_bounds.h"
#include "camera_fragment_spirv.h"
#include "model_packet_trial.h"
#include "crowd_coverage_plan.h"
#include "crowd_shadow_choice.h"
#include "point_light_shadow.h"
#ifdef _WIN32
#include "point_rigid_clusters.h"
#endif
#include <cassert>
#include <cstdio>

using namespace NorthlightReplayBounds;
using namespace NorthlightReplayBoundsJob;
using NorthlightDrawSnapshot::Mesh;

static void earlyShadowBounds(){
    struct Packet {
        std::shared_ptr<const Mesh> shared;
        const float* constants=nullptr;
        std::shared_ptr<const Prepared> boundsPrepared;
        Bounds pointBounds;
        WorkInfo boundsWork;
        const void* originalShader=nullptr;
        const void* decl=nullptr;
        bool selfShadow=false;
        const float* position()const{return nullptr;}
    };
    Packet other,self;self.selfShadow=true;
    std::vector<Packet*> packets(1024,&other);
    packets[765]=&self;
    float inverse[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    NorthlightCrowdShadow::Prediction prediction;
    const auto count=packets.size();
    assert(!prediction.ready(count));
    assert(!prediction.finish(7,packets,count,false));
    assert(prediction.ready(count)&&!prediction.ready(count-1));
    // Gathering precedes selection. Previous priorities can schedule work
    // but cannot change a current packet's actual self flag.
    packets[765]=&other;
    NorthlightReplayBoundsNear::List priority;
    priority.begin(inverse,true,nullptr,false);
    std::vector<Item> items;
    assert(gather(items,packets,[](auto,auto){return std::shared_ptr<const Prepared>{};},&priority,&prediction));
    assert(priority.ring[0].size()==1&&priority.ring[0][0]==765&&!other.selfShadow);
    prediction.issued(inverse);
    assert(prediction.matches(8,count,inverse)&&!prediction.ready(count));
    assert(!prediction.matches(9,count,inverse)&&!prediction.matches(8,count+1,inverse));
    inverse[12]=1;assert(!prediction.matches(8,count,inverse));inverse[12]=0;
    packets[765]=&self;
    assert(prediction.finish(8,packets,count,false));
    prediction.issued(inverse);
    packets[765]=&other;packets[17]=&self;
    assert(!prediction.finish(9,packets,count,false)&&!prediction.ready(count));
    for(unsigned i=10;i<18;++i)assert(!prediction.finish(i,packets,count,false));
    assert(prediction.ready(count));
    prediction.issued(inverse);
    // A removed actor and a newly injected prop can leave the total unchanged.
    assert(!prediction.finish(18,packets,count,true)&&!prediction.ready(count));
    prediction.reset();
    assert(!prediction.finish(19,packets,count-1,false)&&!prediction.ready(count));
    assert(!prediction.finish(20,packets,count,false)&&prediction.ready(count));
    prediction.issued(inverse);
    prediction.cancel();
    assert(!prediction.matches(21,count,inverse)&&!prediction.ready(count));
    prediction.reset();
    packets.resize(count-1);
    assert(!prediction.finish(21,packets,packets.size(),false)&&!prediction.ready(packets.size()));
}

static void earlyShadowChoice(){
    namespace Policy=NorthlightActorShadowSelection;
    struct Output {Policy::Draw item;};
    std::vector<Output> outputs(256);
    NorthlightJobs::System jobs;
    NorthlightCrowdShadow::Choice choice;
    Policy::Scratch scratch,referenceScratch;
    Policy::History history,reference;
    Policy::Result result;
    std::vector<Policy::Draw> draws;
    float eye[3]{},pivot[3]{0,8,0};
    Policy::Radius radius{40,eye,true,true};
    const unsigned count=unsigned(outputs.size());
    const auto start=[&](unsigned frame){
        return choice.start(jobs,frame,count,outputs.data(),count,history,65536,radius.yards,eye,pivot);
    };
    const auto take=[&](unsigned frame,unsigned n){
        return choice.adopt(jobs,frame,n,65536,radius,pivot,history,draws,scratch,result);
    };
    assert(!start(0)&&jobs.start(4));
    for(unsigned frame=1;frame<=60;++frame){
        draws.clear();
        for(unsigned i=0;i<count;++i){
            Policy::Draw item;
            item.index=i;item.group=i;item.key=i+1;item.bytes=1024;
            item.known=true;item.rigid=i%2;item.bone=item.rigid?1.f:0.f;
            item.at[0]=float(int(i/2)%16-8);item.at[1]=float(i/32)*8.f+float(frame)*.05f;
            item.distanceSquared=item.at[0]*item.at[0]+item.at[1]*item.at[1];
            outputs[i].item=item;draws.push_back(item);
        }
        assert(start(frame)&&!start(frame));
        assert(choice.pendingFor(frame,count)&&!choice.pendingFor(frame+1,count)&&!choice.pendingFor(frame,count+1));
        auto expected=draws;
        const auto check=Policy::choose(expected,referenceScratch,65536,reference,false,pivot,Policy::active(),&radius);
        assert(take(frame,count)&&!take(frame,count));
        assert(!choice.pendingFor(frame,count));
        assert(history.size()==reference.size()&&history.selfHold()==reference.selfHold());
        assert(result.kept==check.kept&&result.dropped==check.dropped&&result.toggles==check.toggles);
        assert(scratch.actors.size()==referenceScratch.actors.size());
        for(unsigned i=0;i<count;++i)assert(draws[i].keep==expected[i].keep);
        for(size_t i=0;i<scratch.actors.size();++i){
            const auto& a=scratch.actors[i];const auto& b=referenceScratch.actors[i];
            assert(a.self==b.self&&a.body==b.body&&a.outside==b.outside);
        }
    }
    const auto* original=draws.data();
    assert(start(61)&&!take(62,count));
    assert(start(62)&&!take(62,count+1));
    assert(start(63));eye[1]=1;assert(!take(63,count));eye[1]=0;
    assert(start(64));pivot[2]=1;assert(!take(64,count));pivot[2]=0;
    assert(start(65));radius.yards=20;assert(!take(65,count));
    assert(start(66));choice.cancel(jobs);assert(!take(66,count));
    assert(original==draws.data()&&history.size()==reference.size());
    // The owner may leave its destination empty after validating joined
    // outputs. A stale joined count must still reject the worker snapshot.
    std::vector<Policy::Draw> empty;
    const auto joined=[&](unsigned frame,unsigned n){
        return choice.adopt(jobs,frame,count,65536,radius,pivot,history,empty,scratch,result,n);
    };
    assert(start(67)&&!joined(67,count-1)&&empty.empty());
    assert(start(68)&&!joined(68,count+1)&&empty.empty());
    assert(start(69));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!choice.readyFor(69,count)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    assert(choice.readyFor(69,count)&&!choice.readyFor(69,count+1)&&!choice.readyFor(68,count));
    assert(joined(69,count)&&empty.size()==count&&!choice.readyFor(69,count));
}

static void cameraCoverage(){
    using namespace NorthlightCrowdCamera;
    const Box target{1,1,11,11,.75f};
    Box pair[]={{0,0,7,12,.5f},{5,0,12,12,.5f}};
    assert(covered(target,pair,2)&&!covered(target,pair,1));
    pair[1].left=6;
    assert(!covered(target,pair,2)); // insufficient seam
    pair[1].left=5;pair[0].z=.8f;
    assert(!covered(target,pair,2)); // one half behind the tested depth
    pair[0]={1,1,11,7,.6f};pair[1]={1,5,11,11,.75f};
    assert(covered(target,pair,2));
    pair[1].z=0;
    assert(!covered(target,pair,2));
    float rows[12]{};
    const auto a=Root::read(rows);
    rows[11]=10;
    const auto b=Root::read(rows);
    assert(a.known&&a.xyz!=b.xyz&&!Root::read(nullptr).known);
    CoverageBatch<16,8> batch{};
    for(unsigned i=0;i<16;++i)batch.entries[i]={target,i%2?a:b,i};
    batch.size=16;batch.build();
    assert(batch.shared==14&&batch.removed==14&&batch.emit[0]&&batch.emit[8]);
    for(unsigned i=0;i<16;i+=2)batch.entries[i].retry=batch.retryOrder(i,123);
    batch.build();
    for(unsigned i=0;i<16;++i)assert((batch.entries[batch.order[i]].retry!=0)==(i>=8));
    // Independent grid oracle. No removed sample may depend on another
    // query or on a farther rectangle, even for partial groups.
    unsigned seed=17;
    auto next=[&](){seed=1664525u*seed+1013904223u;return (seed>>16)%8;};
    for(unsigned round=0;round<500;++round){
        batch.size=1+round%16;
        for(unsigned j=0;j<batch.size;++j){
            float x=float(next()),y=float(next());
            batch.entries[j]={{x,y,x+1+next(),y+1+next(),.1f+.1f*next()},next()%2?a:b,j};
            if((round+j)%3==0)batch.entries[j].retry=batch.retryOrder(j,round);
        }
        batch.build();
        unsigned seen=0,removed=0;
        for(unsigned i=0;i<batch.size;++i){
            const auto idx=batch.order[i];
            assert(idx<batch.size&&!(seen&(1u<<idx)));seen|=1u<<idx;
            if(batch.emit[i])continue;
            ++removed;
            const auto& box=batch.entries[idx].box;
            for(float x=box.left;x<box.right;++x)for(float y=box.top;y<box.bottom;++y){
                bool hit=false;
                for(unsigned j=i-i%8;j<i;++j)if(batch.emit[j])
                    hit|=batch.entries[batch.order[j]].box.contains({x,y,x+1,y+1,box.z});
                assert(hit);
            }
        }
        assert(removed==batch.removed);
    }
}

static void cameraPolicy(){
    using NorthlightCrowdCamera::Demand;
    Demand d;
    const auto dense=[&](unsigned saved,unsigned errors=0){
        d.seen=Demand::MinDraws;
        d.finish(10,saved,errors);
    };
    d.seen=Demand::MinDraws-1;d.finish(0,0,0);
    assert(!d.active&&!d.seen);
    dense(0);assert(d.active&&!d.age);
    dense(0);assert(d.age==1&&!d.misses);
    dense(0);dense(10);assert(d.active&&d.misses==2);
    dense(21);assert(!d.misses);
    dense(20,1);dense(0);dense(0);
    assert(!d.active&&d.idle==Demand::Cooldown);
    for(unsigned i=1;i<Demand::Cooldown;++i){dense(0);assert(!d.active);}
    dense(0);assert(d.active&&!d.age);
    for(unsigned i=0;i<Demand::Refresh;++i)dense(21);
    assert(d.active&&!d.age);
    d.finish(0,0,0);assert(!d.active);
    for(unsigned draws:{Demand::MinDraws,3900u,8000u}){
        Demand window;
        for(unsigned frame=0;frame<2*Demand::Refresh;++frame){
            unsigned visits=0;
            for(unsigned i=0;i<draws;++i)if(window.visit()){
                assert(window.active);
                assert((i==window.issueAt&&window.age)||(i>=window.first&&i<window.first+Demand::Window));
                ++visits;
            }
            assert(visits==(frame?Demand::Window+unsigned(window.age!=0):0u));
            window.finish(4,24,0);
            assert(window.first+Demand::Window<=draws&&window.issueAt<window.first);
            if(frame>=2)assert(window.age>=2&&window.first==draws-Demand::Window);
        }
    }

    using namespace NorthlightActorDraw;
    const CameraDepth opaque{true,true,false,false},overlay{true,false,false,false};
    assert(overlay.early(true)&&!opaque.early(true)&&opaque.early(false));
    for(const auto hazard:{CameraDepth{},CameraDepth{true,false,true,false},CameraDepth{true,false,false,true}}){
        assert(!hazard.early(false)&&!hazard.hidden(true,true,true,true));
    }
    for(unsigned i=0;i<16;++i)
        assert(opaque.hidden(i&1,i&2,i&4,i&8)==(i==15));

    // A translated fragment can kill samples. Its instruction stream
    // below the execution modes must remain byte-identical.
    std::vector<uint32_t> fs={0x07230203,0x10000,0,4,0,0x5000f,4,2,0x6e69616d,0,
                              0x30010,2,7,0x100fc};
    const auto result=earlyFragment(fs.data(),fs.size());
    assert(result.size()==fs.size()+3&&result[13]==0x30010&&result[14]==2&&result[15]==9&&result.back()==fs.back());
    assert(earlyFragment(result.data(),result.size()).empty());
    for(unsigned mode:{9,12,14,15}){
        fs[12]=mode;assert(earlyFragment(fs.data(),fs.size()).empty());
    }
    fs[12]=7;fs[6]=0;assert(earlyFragment(fs.data(),fs.size()).empty());
    fs[6]=4;fs.back()=0x50000;assert(earlyFragment(fs.data(),fs.size()).empty());
    fs.back()=0;assert(earlyFragment(fs.data(),fs.size()).empty());
    fs.pop_back();
    fs.insert(fs.end(),{0x40048,5,0,24,0x3001e,5,1,0x40020,6,12,5,0x4003b,6,7,12});
    assert(!earlyFragment(fs.data(),fs.size()).empty());
    fs[16]=35; // Writable storage, even with no visible color change.
    assert(earlyFragment(fs.data(),fs.size()).empty());
}

static void cameraEnclosure(){
    using NorthlightCrowdCamera::project;
    for(float sign:{-1.f,1.f}){
        const D3DVIEWPORT9 vp{20,37,3840,2160,.1f,.94f};
        float c[16]={1.2f,0,0,0,0,1.8f,0,0,0,0,sign*1.0001f,-.2f,0,0,sign,0};
        for(float x:{-2.f,-.5f,.5f})for(float y:{-1.5f,-.25f,1.f}){
            Bounds b{{x,y,sign>0?5.f:-8.f},{x+1,y+.75f,sign>0?8.f:-5.f},true};
            const auto box=project(b,c,vp),query=box.predict();
            assert(box.valid()&&query.contains(box));
            for(float z:{5.f,6.f,8.f})for(float u:{x,x+1})for(float v:{y,y+.75f}){
                const double px=vp.X+vp.Width*.5*(1+u*c[0]/z);
                const double py=vp.Y+vp.Height*.5*(1-v*c[5]/z);
                const double depth=vp.MinZ+(vp.MaxZ-vp.MinZ)*(sign*c[10]+c[11]/z);
                assert(box.left<px&&box.right>px&&box.top<py&&box.bottom>py&&box.z<depth);
            }
            auto moved=box;moved.left=query.left-1;assert(!query.contains(moved));
            moved=box;moved.z=query.z-.000001f;assert(!query.contains(moved));
            moved=box;moved.top=NAN;assert(!query.contains(moved));
            b.valid=false;assert(!query.contains(project(b,c,vp)));
            b.valid=true;b.low[2]=-1;b.high[2]=1;assert(!project(b,c,vp).valid());
        }
        Bounds b{{0,0,sign>0?5.f:-8.f},{1,1,sign>0?8.f:-5.f},true};
        for(float x:{-6.f,-4.f,0.f,3.f,5.f})for(float y:{-4.f,-2.f,0.f,2.f,3.f}){
            Bounds edge{{x,y,b.low[2]},{x+1,y+1,b.high[2]},true};
            const auto part=project(edge,c,vp,true),query=part.predict().clipped(vp);
            if(part.valid()){
                assert(query.contains(part)&&query.left>=vp.X&&query.right<=vp.X+vp.Width);
                assert(query.top>=vp.Y&&query.bottom<=vp.Y+vp.Height);
            }
            for(float z:{5.f,6.f,8.f})for(float u:{x,x+.5f,x+1})for(float v:{y,y+.5f,y+1}){
                const double px=vp.X+vp.Width*.5*(1+u*c[0]/z);
                const double py=vp.Y+vp.Height*.5*(1-v*c[5]/z);
                if(px<vp.X||py<vp.Y||px>=vp.X+vp.Width||py>=vp.Y+vp.Height)continue;
                assert(part.valid()&&part.left<=px&&part.right>px&&part.top<=py&&part.bottom>py);
                assert(part.z<vp.MinZ+(vp.MaxZ-vp.MinZ)*(sign*c[10]+c[11]/z));
            }
        }
        auto off=b;off.low[0]=10;off.high[0]=11;assert(!project(off,c,vp,true).valid());
        off=b;off.low[2]=-1;off.high[2]=1;assert(!project(off,c,vp,true).valid());
        c[2]=.01f;assert(!project(b,c,vp).valid());
        assert(!project(b,c,vp,true).valid());
        c[2]=0;c[11]=.1f;assert(!project(b,c,vp).valid());
        c[11]=NAN;assert(!project(b,c,vp).valid());
    }
}

#ifdef _WIN32
static void rigidClusterBounds(const NorthlightActorDeformation::Program& program){
    using namespace NorthlightActorDeformation;
    using Clusters=NorthlightPointShadow::RigidClusters;
    Clusters cache;
    D3DVERTEXELEMENT9 decl[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
    auto mesh=std::make_shared<Mesh>();mesh->vertexCount=6;mesh->primitiveCount=2;mesh->indexed=true;
    auto& stream=mesh->streams[0];stream.stride=36;stream.bytes.resize(6*36);
    for(unsigned i=0;i<6;++i){
        const float xyz[]={float(i<3?-40:40),i%3==0?-1.f:1.f,float(i%3==2),1.f};
        std::memcpy(stream.bytes.data()+i*36,xyz,16);
    }
    mesh->indices={0,1,2,3,4,5};
    NorthlightLocalLights::Light light{};light.attenuationEnd=12;
    float matrices[6][16];
    for(unsigned f=0;f<6;++f)assert(NorthlightPointShadow::faceMatrix(light.position,.1f,12,f,matrices[f]));
    const NorthlightPointShadow::FaceClip clip(matrices,light);
    float rows[1024]={},basis[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    std::memcpy(rows+31*4,basis,12*sizeof(float));
    auto prepare=[&](const auto& source,const auto& pr){
        cache.invalidate();assert(cache.mask(0,clip,63)==63);
        const bool ok=cache.begin(3)&&cache.add(0,source,pr,decl,2,rows,basis);
        assert(cache.mask(1,clip,5)==5);
        if(!ok)assert(cache.mask(0,clip,63)==63);
        return ok;
    };
    assert(prepare(mesh,program)&&!cache.mask(0,clip,63)&&cache.scannedIndices()==6);
    // Both pillars fall in the same grid cell when the mesh also covers
    // a distant wing. Its ordered index runs still leave the lamp clear.
    auto wing=std::make_shared<Mesh>(*mesh);
    wing->vertexCount=9;wing->primitiveCount=96;
    auto& ws=wing->streams[0];ws.bytes.resize(9*ws.stride);
    for(unsigned i=6;i<9;++i){
        const float xyz[]={400.f,i==6?-1.f:1.f,float(i==8),1.f};
        std::memcpy(ws.bytes.data()+i*ws.stride,xyz,16);
    }
    wing->indices.clear();
    for(unsigned section=0;section<3;++section)for(unsigned i=0;i<32;++i)
        for(unsigned j=0;j<3;++j)wing->indices.push_back(section*3+j);
    assert(prepare(wing,program));
    assert(cache.mask(0,clip,63)==0);
    rows[127]=-38;
    assert(prepare(wing,program)&&!cache.scannedIndices()&&cache.mask(0,clip,63)==1);
    rows[127]=38;
    assert(prepare(wing,program)&&cache.mask(0,clip,63)==2);
    rows[127]=0;
    // A partial block at the end can contain the only triangle near a lamp.
    auto tail=std::make_shared<Mesh>(*wing);++tail->primitiveCount;
    tail->indices.insert(tail->indices.end(),{0,1,6});
    assert(prepare(tail,program)&&cache.mask(0,clip,63));
    // Spatial partitioning must still reject interleaved distant pillars.
    auto interleaved=std::make_shared<Mesh>(*mesh);
    interleaved->primitiveCount=96;interleaved->indices.clear();
    for(unsigned i=0;i<48;++i)for(unsigned j=0;j<6;++j)interleaved->indices.push_back(j);
    assert(prepare(interleaved,program)&&!cache.mask(0,clip,63));
    for(unsigned i=0;i<256;++i){
        // Same immutable input, different poses, reflected axes, seams and translations.
        const float angle=float(i)*.27f;
        rows[124]=std::cos(angle);rows[125]=std::sin(angle);
        rows[128]=-rows[125];rows[129]=rows[124];rows[134]=i%2?-1.f:1.f;
        for(unsigned j=0;j<3;++j){
            rows[127+4*j]=float(4100+193*j)+std::sin(angle+float(j))*22;
            basis[12+j]=float(i%2?-40:40)*rows[124+4*j]-rows[127+4*j]+std::cos(angle*4+j)*6;
        }
        assert(prepare(mesh,program)&&!cache.scannedIndices());
        std::vector<Position> points;
        assert(worldPositions(program,*mesh,decl,2,rows,basis,points)&&points.size()==6);
        unsigned required=0;
        for(unsigned tri:{0u,3u}){
            float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
            for(unsigned k=tri;k<tri+3;++k){
                const auto& v=points[mesh->indices[k]];
                const float xyz[]={v.x,v.y,v.z};
                for(unsigned j=0;j<3;++j){lo[j]=std::min(lo[j],xyz[j]);hi[j]=std::max(hi[j],xyz[j]);}
            }
            required|=clip.mask(lo,hi,true);
        }
        assert(required&&!(required&~cache.mask(0,clip,63)));
        for(unsigned f=0;f<64;++f)assert(cache.mask(0,clip,f)==(cache.mask(0,clip,63)&f));
    }
    decl[0].Type=D3DDECLTYPE_FLOAT4;assert(!prepare(mesh,program));decl[0].Type=D3DDECLTYPE_FLOAT3;
    decl[0].Offset=4;assert(!prepare(mesh,program));decl[0].Offset=0;
    auto bad=program;bad.definitions[0].value[0]=.5f;buildKernel(bad);assert(!prepare(mesh,bad));
    rows[127]=NAN;assert(!prepare(mesh,program));rows[127]=0;
    auto invalid=std::make_shared<Mesh>(*mesh);invalid->indices.back()=6;
    assert(!prepare(invalid,program));
    invalid=std::make_shared<Mesh>(*mesh);invalid->streams[0].bytes.pop_back();assert(!prepare(invalid,program));
    invalid=std::make_shared<Mesh>(*mesh);invalid->indices.pop_back();assert(!prepare(invalid,program));
    invalid=std::make_shared<Mesh>(*mesh);invalid->topology=D3DPT_TRIANGLESTRIP;assert(!prepare(invalid,program));
    invalid=std::make_shared<Mesh>(*mesh);const float nan=NAN;
    std::memcpy(invalid->streams[0].bytes.data(),&nan,4);assert(!prepare(invalid,program));
    cache.release();
    assert(!cache.begin(4097)&&cache.mask(0,clip,63)==63);
    cache.invalidate();
    assert(cache.begin(3));
    auto big=std::make_shared<Mesh>(*mesh);
    big->primitiveCount=Clusters::IndexLimit/3;
    big->indices.resize(3*big->primitiveCount);
    assert(cache.add(0,big,program,decl,2,rows,basis));
    assert(!cache.add(1,mesh,program,decl,2,rows,basis)&&cache.mask(1,clip,63)==63);
    // The failed addition must not poison the next frame or pin the source.
    std::weak_ptr<const Mesh> weak=big;big.reset();assert(weak.expired());
    assert(prepare(mesh,program)&&cache.scannedIndices()==6);

    // Holding the source meshes in the world cache must not pin the first
    // room in the cluster cache after the lights have moved across town.
    cache.release();
    const float identity[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    std::memcpy(rows+31*4,identity,12*sizeof(float));
    std::vector<std::shared_ptr<Mesh>> rooms;
    for(unsigned i=0;i<128;++i)rooms.push_back(std::make_shared<Mesh>(*mesh));
    assert(cache.begin(rooms.size()));
    for(unsigned j=0;j<rooms.size();++j)
        assert(cache.add(j,rooms[j],program,decl,2,rows,identity)&&!cache.mask(j,clip,63));
    for(unsigned frame=0;frame<4;++frame){
        cache.invalidate();assert(cache.begin(65));
        // Reverse the order. The second half of the first batch is idle,
        // but those meshes remain alive and could be drawn by another pass.
        const bool entered=cache.add(0,wing,program,decl,2,rows,identity);
        assert(cache.mask(0,clip,63)==(entered?0u:63u));
        for(unsigned j=0;j<64;++j)
            assert(cache.add(j+1,rooms[63-j],program,decl,2,rows,identity)&&!cache.mask(j+1,clip,63));
        std::printf("RIGID_REVISIT frame=%u fresh=%d scanned=%zu mask=%u\n",frame,int(entered),
                    cache.scannedIndices(),cache.mask(0,clip,63));
        std::fflush(stdout);
        if(frame>=1)assert(entered);
        assert(cache.scannedIndices()<=wing->indices.size());
        if(frame>=2)assert(!cache.scannedIndices());
    }
}

static void rigidShadowBounds(){
    using namespace NorthlightActorDeformation;
    D3DVERTEXELEMENT9 decl[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
    auto mesh=std::make_shared<Mesh>();mesh->vertexCount=6;mesh->primitiveCount=2;mesh->topology=D3DPT_TRIANGLELIST;
    auto& stream=mesh->streams[0];stream.stride=36;stream.bytes.resize(6*36);
    for(unsigned i=0;i<6;++i){
        const float xyz[]={i%2?80.f:-80.f,float(i%3)*.1f,float(i/3),2.f};
        std::memcpy(stream.bytes.data()+i*36,xyz,16);
    }
    NorthlightLocalLights::Light light{};light.position[1]=-18;light.position[2]=.5f;light.attenuationEnd=12;
    float matrices[6][16];
    for(unsigned f=0;f<6;++f)assert(NorthlightPointShadow::faceMatrix(light.position,.1f,light.attenuationEnd,f,matrices[f],256));
    const NorthlightPointShadow::FaceClip clip(matrices,light);
    const auto faces=[&](const Bounds& b){return clip.mask(b.low,b.high,b.valid);};
    for(unsigned move=0;move<4;++move){
        Program p;p.major=move%2?2:3;p.positionRegister=0;p.inputs={{0,D3DDECLUSAGE_POSITION,0}};
        p.definitions={{0,{1,0,0,0}}};
        unsigned axis=0;
        for(unsigned i=0;i<4;++i){
            Operation op{};
            if(i==move){op.code=1;op.destination=0x80080000;op.source[0].token=0xa0000000;}
            else{op.code=9;op.destination=0x80000000u|(1u<<(16+axis));
                op.source[0].token=0xa0e4001fu+axis++;op.source[1].token=0x90e40000;}
            p.operations.push_back(op);
        }
        buildKernel(p);assert(p.kernel.rigidMove==move+1);
        rigidClusterBounds(p);
        auto key=EnvelopeCache::prepareProgram(p,decl,2);assert(key);
        float rows[1024]={},basis[]={.6f,.8f,0,0,-.8f,.6f,0,0,0,0,1,0,0,0,0,1};
        std::memcpy(rows+31*4,basis,12*sizeof(float));
        Cache shadows;shadows.enableShadowWeightSupport();shadows.beginFrame(false);
        EnvelopeCache other;other.beginFrame(false);
        Bounds box,wide;Budget budget;WorkInfo info;
        assert(shadows.calculatePreparedPhase(*key,*mesh,mesh,rows,basis,budget,box,EnvelopeCache::Stage::All)==Status::Valid);
        assert(other.calculatePrepared(*key,*mesh,mesh,rows,basis,budget,wide)==Status::Valid);
        assert(faces(wide)==63);
        std::printf("RIGID_SHADOW move=%u width=%.4f faces=%u reference=%u\n",move,box.high[1]-box.low[1],faces(box),faces(wide));
        std::fflush(stdout);
        assert(box.low[1]<=0&&box.high[1]>=.2f&&box.high[1]<.21f&&!faces(box));
        // A camera move must restore all affected faces without revisiting the source.
        basis[13]=-18.1f;shadows.beginFrame(false);budget={};
        assert(shadows.calculateCheap(*key,*mesh,mesh,rows,basis,budget,box,info)==Status::Valid);
        assert(faces(box)==63&&budget.vertices==0&&budget.operations==4);
        for(unsigned pose=0;pose<256;++pose){
            for(unsigned j=0;j<12;++j)rows[31*4+j]=std::sin(float(pose+17*j))*(j%4==3?4000.f:3.f);
            basis[0]=basis[5]=std::cos(float(pose));basis[1]=std::sin(float(pose));basis[4]=-basis[1];
            for(unsigned j=0;j<3;++j)basis[12+j]=-(basis[j]*rows[127]+basis[j+4]*rows[131]+basis[j+8]*rows[135]);
            shadows.beginFrame(false);budget={};
            assert(shadows.calculateCheap(*key,*mesh,mesh,rows,basis,budget,box,info)==Status::Valid);
            std::vector<Position> points;
            assert(worldPositions(p,*mesh,decl,2,rows,basis,points)&&points.size()==6);
            for(const auto& v:points){
                const float xyz[]={v.x,v.y,v.z};
                for(unsigned j=0;j<3;++j)assert(box.low[j]<=xyz[j]&&xyz[j]<=box.high[j]);
            }
        }
        auto check=[&](D3DVERTEXELEMENT9* layout,Status expected){
            auto prepared=EnvelopeCache::prepareProgram(p,layout,2);assert(prepared);
            shadows.beginFrame(false);other.beginFrame(false);budget={};
            assert(shadows.calculatePreparedPhase(*prepared,*mesh,mesh,rows,basis,budget,box,EnvelopeCache::Stage::All)==expected);
            assert(other.calculatePrepared(*prepared,*mesh,mesh,rows,basis,budget,wide)==expected);
            if(expected==Status::Valid)assert(!std::memcmp(box.low,wide.low,12)&&!std::memcmp(box.high,wide.high,12));
            else assert(!box.valid&&faces(box)==63);
        };
        D3DVERTEXELEMENT9 explicitW[]={decl[0],decl[1]};explicitW[0].Type=D3DDECLTYPE_FLOAT4;
        check(explicitW,Status::Valid);
        rows[127]=NAN;check(decl,Status::Unsupported);
        rows[127]=2000000;check(decl,Status::Unsupported);
        rows[127]=0;p.definitions[0].value[0]=std::nextafter(1.f,0.f);buildKernel(p);
        check(decl,Status::Unsupported);
    }
}
#endif

static void entryBounds(){
#ifdef _WIN32
    rigidShadowBounds();
#endif
    using namespace NorthlightActorDeformation;
    const D3DVERTEXELEMENT9 decl[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
                                  {0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},D3DDECL_END()};
    auto source=std::make_shared<Mesh>();source->vertexCount=6;source->primitiveCount=2;
    source->topology=D3DPT_TRIANGLELIST;source->indexed=false;
    auto& stream=source->streams[0];stream.stride=16;stream.bytes.resize(96);
    for(unsigned i=0;i<6;++i){
        const float xyz[]={float(i)-3,float(i%3)-1,float(i%2)*2};
        std::memcpy(stream.bytes.data()+16*i,xyz,12);stream.bytes[16*i+12]=i<3?0:74;
    }
    for(unsigned variant=0;variant<3;++variant){
        Program p;p.major=3;p.positionRegister=0;p.inputs={{0,D3DDECLUSAGE_POSITION,0}};
        auto op=[&](unsigned code,unsigned dst,unsigned a,unsigned b=0,unsigned addr=0){
            Operation o;o.code=code;o.destination=dst;o.source[0].token=a;o.source[0].address=addr;
            o.source[1].token=b;p.operations.push_back(o);
        };
        p.skinned=true;p.inputs.push_back({1,D3DDECLUSAGE_BLENDINDICES,0});
        if(variant!=2)p.definitions={{0,{3,1,0,0}}};
        if(!variant)p.definitions.push_back({127,{5,6,7,8}});
        op(1,0x80080000,0xa0550000);op(5,0x80010001,0xa0000000,0x90000001);
        op(46,0xb0010000,0x80000001);
        for(unsigned j=0;j<3;++j)op(9,0x80000000u|(1u<<(16+j)),0xa0e4201fu+j,0x90e40000,0xb0000000);
        buildKernel(p);assert(p.kernel.singleSkin());
        auto key=EnvelopeCache::prepareProgram(p,decl,3);assert(key);
        float bank[1024]={3,1},basis[16]={};
        for(unsigned i=0;i<4;++i)basis[5*i]=1;
        EnvelopeCache cache;cache.beginFrame(false);
        EnvelopeCache::SingleView shape;
        assert(!cache.singleView(*key,source,shape));
        Budget budget;Bounds result;
        assert(cache.calculatePrepared(*key,*source,source,bank,basis,budget,result)==Status::Valid);
        assert(cache.singleView(*key,source,shape));
#ifdef _WIN32
        {
            // Standard client stream. Rotate camera and bone in opposite
            // directions so view-space boxing used to expand a thin object.
            auto typedShadow=std::make_shared<Mesh>();typedShadow->vertexCount=6;typedShadow->primitiveCount=2;
            typedShadow->topology=D3DPT_TRIANGLELIST;
            auto& data=typedShadow->streams[0];data.stride=20;data.bytes.resize(120);
            for(unsigned i=0;i<6;++i){
                const float point[]={i%2?-8.f:8.f,float(i%3)*.1f,0};
                std::memcpy(data.bytes.data()+20*i,point,12);data.bytes[20*i+16]=i<3?0:74;
            }
            D3DVERTEXELEMENT9 layout[]={decl[0],decl[1],decl[2]};layout[1].Offset=16;
            auto prepared=EnvelopeCache::prepareProgram(p,layout,3);assert(prepared);
            Cache shadows;shadows.enableShadowWeightSupport();shadows.beginFrame(false);
            Budget work;Bounds tight,wide;WorkInfo info;
            const float rotated[]={.6f,.8f,0,0,-.8f,.6f,0,0,0,0,1,0,0,0,0,1};
            const float rotation[]={.6f,.8f,0,0,-.8f,.6f,0,0,0,0,1,0};
            float rows[1024]={3,1};
            for(unsigned first:{31u,253u})std::memcpy(rows+4*first,rotation,sizeof rotation);
            tight.valid=true;
            assert(shadows.calculateCheap(*prepared,*typedShadow,typedShadow,rows,rotated,work,tight,info)==Status::Budget);
            assert(!tight.valid&&info.kind==WorkKind::Cold);
            assert(shadows.calculatePreparedPhase(*prepared,*typedShadow,typedShadow,rows,rotated,work,tight,EnvelopeCache::Stage::All)==Status::Valid);
            assert(cache.calculatePrepared(*prepared,*typedShadow,typedShadow,rows,rotated,work,wide)==Status::Valid);
            assert(wide.high[1]>7&&tight.low[1]<=0&&tight.high[1]>=.2f&&tight.high[1]<.21f);
            // Without the proven typed stream layout the original interval stays in use.
            Bounds fallback;
            assert(shadows.calculatePreparedPhase(*key,*source,source,rows,rotated,work,fallback,EnvelopeCache::Stage::All)==Status::Valid);
            assert(cache.calculatePrepared(*key,*source,source,rows,rotated,work,wide)==Status::Valid);
            assert(!std::memcmp(fallback.low,wide.low,12)&&!std::memcmp(fallback.high,wide.high,12));
            for(unsigned pose=0;pose<128;++pose){
                for(unsigned first:{31u,253u})for(unsigned j=0;j<12;++j)
                    rows[4*first+j]=std::sin(float(pose+17*j+first))*(j%4==3?4000.f:3.f);
                shadows.beginFrame(false);
                assert(shadows.calculateCheap(*prepared,*typedShadow,typedShadow,rows,rotated,work,tight,info)==Status::Valid);
                assert(info.paletteFirst==0&&info.paletteSpan==75);
                std::vector<Position> points;
                assert(worldPositions(p,*typedShadow,layout,3,rows,rotated,points)&&points.size()==6);
                for(const auto& v:points){
                    const float xyz[]={v.x,v.y,v.z};
                    for(unsigned axis=0;axis<3;++axis)assert(tight.low[axis]<=xyz[axis]&&xyz[axis]<=tight.high[axis]);
                }
            }
            Budget exhausted;exhausted.maxOperations=0;
            assert(shadows.calculateCheap(*prepared,*typedShadow,typedShadow,rows,rotated,exhausted,tight,info)==Status::Budget&&!tight.valid);
            rows[255*4+3]=NAN;
            shadows.beginFrame(false);
            assert(shadows.calculateCheap(*prepared,*typedShadow,typedShadow,rows,rotated,work,tight,info)!=Status::Valid&&!tight.valid);
        }
#endif
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        auto typed=std::make_shared<Mesh>();typed->vertexCount=6;typed->primitiveCount=2;
        typed->topology=D3DPT_TRIANGLELIST;
        auto& bytes=typed->streams[0];bytes.stride=20;bytes.bytes.resize(120);
        for(unsigned i=0;i<6;++i){
            std::memcpy(bytes.bytes.data()+20*i,stream.bytes.data()+16*i,12);
            bytes.bytes[20*i+16]=74;
        }
        D3DVERTEXELEMENT9 layout[]={decl[0],decl[1],decl[2]};layout[1].Offset=16;
        auto typedKey=EnvelopeCache::prepareProgram(p,layout,3);assert(typedKey);
        EnvelopeCache aligned(true);aligned.beginFrame(false);
        Item item;item.owner=typed;item.prepared=typedKey;
        PoseStats audit;
        const float basis2[]={.6f,.8f,0,0,-.8f,.6f,0,0,0,0,1,0,100,-777,55,1};
#endif
        for(unsigned pose=0;pose<64;++pose){
            for(unsigned row:{31u,253u})for(unsigned i=0;i<12;++i)
                bank[4*row+i]=std::sin(float(pose+row+17*i))*(i%4==3?100.f:2.f);
            assert(shape.evaluate(bank,result)&&result.valid);
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            Bounds material;
            assert(aligned.calculatePrepared(*typedKey,*typed,typed,bank,basis,budget,material,
                   EnvelopeCache::Stage::All,nullptr,nullptr,&item.replay)==Status::Valid);
            assert(!item.replay.paletteEnd&&item.replay.paletteFirst==74&&item.replay.paletteSpan==75);
            assert(cache.calculatePrepared(*typedKey,*typed,typed,bank,basis2,budget,item.bounds,
                   EnvelopeCache::Stage::All,&item.work)==Status::Valid);
            audit.evaluate(item,basis2,true);assert(audit.compared==pose+1&&!audit.conflicts);
            item.work={};audit.evaluate(item,basis2,false);
            assert(item.work.paletteFirst==74&&item.work.paletteSpan==75&&!item.work.weightedPaletteEnd);
            assert(aligned.calculatePrepared(*key,*source,source,bank,basis,budget,material,
                   EnvelopeCache::Stage::All,nullptr,nullptr,&item.replay)==Status::Valid);
            assert(!item.replay.ready());
#endif
            std::vector<Position> points;
            assert(worldPositions(p,*source,decl,3,bank,basis,points)&&points.size()==6);
            for(const auto& v:points){
                const float xyz[]={v.x,v.y,v.z};
                for(unsigned j=0;j<3;++j)assert(result.low[j]<=xyz[j]&&xyz[j]<=result.high[j]);
            }
        }
        bank[0]=4;
        assert(shape.evaluate(bank,result)==(variant!=2));bank[0]=3;
        bank[4*31+1]=NAN;
        assert(!shape.evaluate(bank,result)&&!result.valid);
        assert(!cache.singleView(*key,{},shape)&&!shape.evaluate(bank,result));
        bank[4*31+1]=1;
        p.definitions.push_back({254,{0,0,0,1}});
        buildKernel(p);
        auto overrideKey=EnvelopeCache::prepareProgram(p,decl,3);assert(overrideKey);
        assert(cache.calculatePrepared(*overrideKey,*source,source,bank,basis,budget,result)==Status::Valid);
        assert(!cache.singleView(*overrideKey,source,shape));
    }
}

#ifdef _WIN32
static void weightedShadowBudget(const std::shared_ptr<Mesh>& small,const std::shared_ptr<const Prepared>& key,const float* basis){
    // Both meshes reference the last palette entry with a zero weight. The
    // sparse walk still validates it, but never visits the holes in between.
    auto large=std::make_shared<Mesh>(*small);
    large->vertexCount=6;large->primitiveCount=2;
    auto& bytes=large->streams[0].bytes;bytes.resize(6*32);
    for(unsigned i=0;i<6;++i){
        std::memcpy(bytes.data()+i*32,small->streams[0].bytes.data()+(i%3)*32,32);
        bytes[i*32+28]=static_cast<unsigned char>(2*i);
        bytes[i*32+29]=static_cast<unsigned char>(2*i+1);
    }
    float pose[1024]={};
    for(unsigned bone=0;bone<75;++bone)for(unsigned k=0;k<3;++k)pose[4*(31+3*bone)+5*k]=1;
    constexpr size_t Count=1722,Wide=951;
    Cache cache;cache.enableShadowWeightSupport();
    for(unsigned frame=0;frame<4;++frame){
        const bool diagnostics=frame%2;
        const bool mixed=frame<2;
        pose[4*31+3]=float(1+frame);
        cache.beginFrame(diagnostics,Count,false);
        Budget reference;
        Bounds expected[2];
        for(unsigned j=0;j<2;++j){
            const auto& mesh=j?large:small;
            assert(cache.calculatePreparedPhase(*key,*mesh,mesh,pose,basis,reference,expected[j],EnvelopeCache::Stage::All)==Status::Valid);
        }
        std::vector<Item> items(Count);
        for(size_t i=0;i<Count;++i){
            items[i].owner=(!mixed||i<Wide)?large:small;
            items[i].prepared=key;items[i].constants=pose;
        }
        cache.beginFrame(diagnostics,Count,false);
        const auto totals=schedule(cache,items,basis);
        std::fprintf(stderr,"SHADOW_WEIGHT_BUDGET packets=%zu valid=%u operations=%zu cap=%zu diagnostics=%u mixed=%u\n",
            Count,totals.valid,totals.boundOperations,cache.operationLimit(),unsigned(diagnostics),unsigned(mixed));
        assert(cache.operationLimit()==BaseOperationLimit&&totals.boundOperations<=BaseOperationLimit);
        assert(mixed?totals.valid==Count:(totals.valid>0&&totals.valid<Count));
        size_t used=0;
        for(const auto& item:items)if(item.bounds.valid){
            const bool wide=item.owner==large;
            const auto& b=expected[wide];
            assert(!std::memcmp(b.low,item.bounds.low,12)&&!std::memcmp(b.high,item.bounds.high,12));
            assert(item.work.skin&&item.work.groups==(wide?13u:3u)&&item.work.weightedPaletteEnd==75);
            used+=item.work.operations;
        }
        assert(used==totals.boundOperations);
    }
    // A one-unit shortfall must refuse the same pose on both evaluation paths.
    for(auto stage:{EnvelopeCache::Stage::Cheap,EnvelopeCache::Stage::All}){
        cache.beginFrame(false,Count,false);
        Budget budget;Bounds b;WorkInfo info;
        budget.maxOperations=13*17-1;
        assert(cache.calculatePreparedPhase(*key,*large,large,pose,basis,budget,b,stage,&info)==Status::Budget);
        assert(!b.valid&&!budget.operations&&info.operations==13*17);
        ++budget.maxOperations;
        assert(cache.calculatePreparedPhase(*key,*large,large,pose,basis,budget,b,stage,&info)==Status::Valid);
        assert(b.valid&&budget.operations==budget.maxOperations);
    }
}
#endif

static void weightedEntryBounds(){
    using namespace NorthlightActorDeformation;
    const D3DVERTEXELEMENT9 decl[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT4,0,D3DDECLUSAGE_BLENDWEIGHT,0},
        {0,28,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},D3DDECL_END()};
    auto source=std::make_shared<Mesh>();source->vertexCount=3;source->primitiveCount=1;
    source->topology=D3DPT_TRIANGLELIST;source->indexed=false;
    auto& stream=source->streams[0];stream.stride=32;stream.bytes.resize(96);
    for(unsigned i=0;i<3;++i){
        const float input[]={float(i),-float(i),1,.25f,.75f,0,0};
        std::memcpy(stream.bytes.data()+32*i,input,sizeof input);
        stream.bytes[32*i+29]=1;stream.bytes[32*i+31]=74;
    }
    Program p;p.major=3;p.positionRegister=0;p.skinned=true;
    p.inputs={{0,0,0},{1,1,0},{2,2,0}};
    auto op=[&](unsigned code,unsigned target,unsigned a,unsigned b=0,unsigned c=0,unsigned aa=0,unsigned ba=0){
        Operation o;o.code=code;o.destination=target;o.source[0].token=a;o.source[0].address=aa;
        o.source[1].token=b;o.source[1].address=ba;o.source[2].token=c;p.operations.push_back(o);
    };
    op(1,0x80080000,0xa0550000);op(5,0x800f0001,0xa0000000,0x90e40002);op(46,0xb00f0000,0x80e40001);
    for(unsigned j=0;j<3;++j){
        const unsigned r=j?2:1,dst=0x800f0000|r,src=0x80e40000|r,matrix=0xa0e4201f+j;
        op(5,dst,0x90550001,matrix,0,0,0xb0550000);op(4,dst,matrix,0x90000001,src,0xb0000000);
        op(4,dst,matrix,0x90aa0001,src,0xb0aa0000);op(4,dst,matrix,0x90ff0001,src,0xb0ff0000);
        op(9,0x80000000u|(1u<<(16+j)),src,0x90e40000);
    }
    float bank[1024]={},basis[16]={};
    for(unsigned i=0;i<4;++i)basis[5*i]=1;
#if defined(_WIN32) || (defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64))
    {
        SkinEnvelope tight,full;tight.cameraSupport=true;
        const Four a[3]={{2,0,0,1},{1,0,0,0},{0,1,74,0}};
        const Four b[3]={{4,0,0,1},{.25f,.75f,0,0},{0,1,74,0}};
        assert(tight.add(a)&&tight.add(b)&&full.add(a)&&full.add(b));
        assert(tight.bones[74].used&&tight.bones[74].validationOnly&&tight.paletteEnd==75);
        assert(!tight.bones[1].validationOnly&&tight.bones[1].low[0]==4);
        float rows[1024]={};rows[31*4]=rows[34*4]=1;rows[34*4+3]=2;rows[253*4+3]=900;
        Bounds box,wide;
        assert(tight.evaluate(rows,basis,box)&&full.evaluate(rows,basis,wide));
        assert(box.low[0]<=2&&box.high[0]>=5.5f&&box.high[0]<7&&wide.high[0]>=900);
        rows[254*4]=NAN;
        assert(!tight.evaluate(rows,basis,box));
        rows[254*4]=0;
        assert(!tight.evaluate(rows,basis,box,nullptr,nullptr,true));
        const Four zero[3]={{10,0,0,1},{0,0,0,0},{0,1,74,0}};
        SkinEnvelope empty;empty.cameraSupport=true;
        assert(empty.add(zero)&&!empty.evaluate(rows,basis,box));
        assert(tight.add(zero)&&tight.evaluate(rows,basis,box)&&box.low[0]<=0&&box.high[0]>=5.5f);
    }
#endif
#ifdef _WIN32
    {
        p.definitions={{0,{3,1,0,0}}};buildKernel(p);
        auto key=EnvelopeCache::prepareProgram(p,decl,4);assert(key);
        weightedShadowBudget(source,key,basis);
        auto displaced=p;displaced.operations.push_back(p.operations.back());
        assert(!SkinEnvelope::supports(displaced));
        // Bone 74 is read by the shader but its weight is zero for every
        // vertex. Its stale transform must not stretch the box behind the light.
        float rows[1024]={};
        for(unsigned row:{31u,34u,253u}){
            for(unsigned axis=0;axis<3;++axis)rows[4*row+axis*5]=1;
            rows[4*row+11]=row==253?-10.f:7.f;
            if(row==253){rows[4*row+3]=-2;rows[4*row+7]=2;}
        }
        float matrices[6][16],center[3]={};
        for(unsigned f=0;f<6;++f)assert(NorthlightPointShadow::faceMatrix(center,.1f,12,f,matrices[f],256));
        const NorthlightPointShadow::FaceClip clip(matrices);
        auto faces=[&](const Bounds& b){return clip.mask(b.low,b.high,b.valid);};
        Cache cache;cache.enableShadowWeightSupport();cache.beginFrame(false);
        Budget budget;Bounds box,wide;WorkInfo info;
        assert(cache.calculatePreparedPhase(*key,*source,source,rows,basis,budget,box,EnvelopeCache::Stage::All)==Status::Valid);
        SkinEnvelope reference;assert(reference.addMesh(p,*source,decl,4)&&reference.evaluate(rows,basis,wide));
        assert(faces(wide)==63&&faces(box)!=0&&(faces(box)&(faces(box)-1))==0);
        const auto initial=faces(box);
        for(unsigned row:{31u,34u})rows[4*row+11]=-8;
        cache.beginFrame(false);
        assert(cache.calculateCheap(*key,*source,source,rows,basis,budget,box,info)==Status::Valid);
        assert(info.weightedPaletteEnd==75&&faces(box)&&!(faces(box)&initial));
        std::vector<Position> points;
        assert(worldPositions(p,*source,decl,4,rows,basis,points)&&points.size()==3);
        for(const auto& v:points){
            const float xyz[]={v.x,v.y,v.z};
            for(unsigned j=0;j<3;++j)assert(box.low[j]<=xyz[j]&&xyz[j]<=box.high[j]);
        }
        // Every inactive row component must still be checked before culling.
        for(unsigned j=0;j<12;++j){
            auto& lane=rows[253*4+j];const float previous=lane;lane=j%2?INFINITY:NAN;
            cache.beginFrame(false);
            assert(cache.calculateCheap(*key,*source,source,rows,basis,budget,box,info)!=Status::Valid);
            size_t operations=0;
            assert(!cache.pointWorld(*key,source,rows,basis,operations,box));
            assert(!box.valid&&faces(box)==63);lane=previous;
        }
        // The narrow point-only box must contain the same shader positions
        // under rotation, non-unit weight sums and changing bone transforms.
        auto posed=std::make_shared<Mesh>(*source);
        auto& bytes=posed->streams[0].bytes;
        const float weights[3][4]={{0,0,0,0},{.35f,.2f,0,0},{.75f,.5f,0,0}};
        for(unsigned j=0;j<3;++j)std::memcpy(bytes.data()+j*32+12,weights[j],16);
        cache.beginFrame(false);
        assert(cache.calculatePreparedPhase(*key,*posed,posed,rows,basis,budget,box,EnvelopeCache::Stage::All)==Status::Valid);
        for(unsigned i=0;i<256;++i){
            float inverse[16];std::copy_n(basis,16,inverse);
            const auto theta=float(i)*.041f;
            inverse[0]=inverse[5]=std::cos(theta);inverse[1]=std::sin(theta);inverse[4]=-inverse[1];
            inverse[12]=float(int(i%17)-8)*731.f;inverse[13]=float(i%7)*211.f;inverse[14]=650;
            rows[31*4+3]=float(int(i%19)-9)*.3f;rows[34*4+7]=float(i%23)*.2f;
            rows[34*4]=std::cos(theta);rows[34*4+1]=-std::sin(theta);
            rows[35*4]=std::sin(theta);rows[35*4+1]=std::cos(theta);
            cache.beginFrame(false);
            size_t operations=0;
            assert(cache.pointWorld(*key,posed,rows,inverse,operations,box)&&box.valid);
            assert(operations==3*(1+88));
            points.clear();assert(worldPositions(p,*posed,decl,4,rows,inverse,points)&&points.size()==3);
            for(const auto& v:points){
                const float xyz[]={v.x,v.y,v.z};
                for(unsigned j=0;j<3;++j)assert(box.low[j]<=xyz[j]&&xyz[j]<=box.high[j]);
            }
        }
        size_t used=cache.operationLimit()-1;
        assert(!cache.pointWorld(*key,posed,rows,basis,used,box)&&used==cache.operationLimit()-1);
        used=0;cache.chargeCheapPreparation(cache.phaseLimit(0));
        assert(!cache.pointWorld(*key,posed,rows,basis,used,box)&&!used);
        cache.beginFrame(false);cache.clear();
        assert(!cache.pointWorld(*key,posed,rows,basis,used,box)&&!used);
    }
#endif
    for(unsigned row:{31u,34u,253u})for(unsigned i=0;i<12;++i)bank[4*row+i]=float(i+row)*.03f;
    // c254 belongs to a zero-weight lane. It still participates in the shader.
    for(unsigned reg:{127u,31u,254u}){
        p.definitions={{0,{3,1,0,0}},{reg,{1,2,3,44}}};buildKernel(p);
        assert(SkinEnvelope::supports(p));
        auto key=EnvelopeCache::prepareProgram(p,decl,4);assert(key);
        EnvelopeCache cache;cache.beginFrame(false);
        Budget budget;Bounds result,oracle;
        assert(cache.calculatePrepared(*key,*source,source,bank,basis,budget,result)==Status::Valid);
        auto shape=cache.cameraSkin(*key,source);
        assert(bool(shape)==(reg==127));
        assert((cache.stats().effectiveCopiedBytes==0)==(reg==127));
        SkinEnvelope reference;assert(reference.addMesh(p,*source,decl,4));
        float resolved[1024];std::memcpy(resolved,bank,sizeof resolved);
        for(const auto& def:p.definitions)std::memcpy(resolved+4*def.reg,def.value.data(),16);
        assert(reference.evaluate(resolved,basis,oracle));
        assert(!std::memcmp(result.low,oracle.low,12)&&!std::memcmp(result.high,oracle.high,12));
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        // The aligned material path must preserve its own rounded result,
        // while the shadow worker gets the exact independent replay interval.
        Item item;item.owner=source;item.prepared=key;
        const auto equal=[](const Bounds& a,const Bounds& b){
            return a.valid&&b.valid&&!std::memcmp(a.low,b.low,12)&&!std::memcmp(a.high,b.high,12);
        };
        EnvelopeCache aligned(true);aligned.beginFrame(false);
        Bounds material,shared;
        assert(aligned.calculatePrepared(*key,*source,source,bank,basis,budget,shared,
               EnvelopeCache::Stage::All,nullptr,nullptr,&item.replay)==Status::Valid);
        assert(reference.evaluate(resolved,basis,material,nullptr,nullptr,true)&&equal(material,shared));
        assert(item.replay.paletteEnd==75&&item.replay.project(basis,result)&&equal(result,oracle));
        PoseStats audit;
        audit.evaluate(item,basis,true);assert(audit.unknown==1&&!item.bounds.valid);
        std::vector<Item> pending{item};
        pending.front().constants=bank;
        PoseStats isolated;
        isolated.verifyFrame(pending,basis);
        assert(!pending.front().bounds.valid&&isolated.recovered==1&&isolated.compared==1&&!isolated.unknown&&!isolated.conflicts);
        std::atomic<bool> stop{true};
        isolated.verifyFrame(pending,basis,&stop);
        assert(isolated.unknown==1&&isolated.recovered==1&&!pending.front().bounds.valid);
        audit.evaluate(item,basis,false);assert(audit.reused==1&&item.work.weightedPaletteEnd==75&&equal(item.bounds,oracle));
        audit.evaluate(item,basis,true);assert(audit.compared==1&&!audit.conflicts);
        item.work.weightedPaletteEnd=74;
        audit.evaluate(item,basis,true);assert(audit.conflicts==1);
        item.work.weightedPaletteEnd=75;item.bounds.low[0]=std::nextafter(item.bounds.low[0],-INFINITY);
        audit.evaluate(item,basis,true);assert(audit.conflicts==2);
        float transform[]={.6f,.8f,0,0,-.8f,.6f,0,0,0,0,1,0,100,-777,55,1};
        for(unsigned n=0;n<128;++n){
            for(unsigned row:{31u,34u,253u})for(unsigned i=0;i<12;++i)
                resolved[4*row+i]=std::sin(float(n+row*7+13*i))*(i%4==3?400.f:4.f);
            assert(reference.evaluate(resolved,basis,material,nullptr,nullptr,true));
            assert(reference.evaluate(resolved,basis,shared,nullptr,nullptr,true,&item.replay)&&equal(material,shared));
            assert(reference.evaluate(resolved,transform,oracle));
            assert(item.replay.project(transform,result)&&equal(result,oracle));
        }
        transform[3]=1;assert(!item.replay.project(transform,result)&&!result.valid);
        transform[3]=0;assert(reference.evaluate(resolved,transform,shared,nullptr,nullptr,true,&item.replay));
        assert(!item.replay.paletteEnd&&!item.replay.project(basis,result));
        resolved[4*254]=NAN;
        assert(!reference.evaluate(resolved,basis,shared,nullptr,nullptr,true,&item.replay)&&!item.replay.paletteEnd);
#endif
    }
}

int main(){
    earlyShadowBounds();
    earlyShadowChoice();
    {
        using Trial=NorthlightModelPacketTrial;
        Trial verify{Trial::Verify},submit{Trial::Submit},rotate{Trial::Rotate};
        assert(!rotate.active(15)&&rotate.active(16)&&!rotate.active(32));
        Trial::Draw observed{true,false,true,1,1};
        verify.finish(observed,true);
        assert(verify.verified==1&&!verify.conflicts);
        observed.coverageBypass=false;verify.finish(observed,true);
        assert(verify.conflicts==1);
        observed.direct=true;submit.finish(observed,true);
        assert(submit.direct==1&&!submit.conflicts);
        observed.submissions=2;submit.finish(observed,true);
        observed.submissions=1;observed.ordinary=0;submit.finish(observed,true);
        observed.ordinary=1;submit.finish(observed,false);
        assert(submit.conflicts==3);
    }
    cameraCoverage();
    cameraPolicy();
    cameraEnclosure();
    entryBounds();
    weightedEntryBounds();
    Cache budgets;
    budgets.beginFrame(false,1024,true);assert(budgets.operationLimit()==BaseOperationLimit);
    budgets.beginFrame(false,1800,true);assert(budgets.operationLimit()==BaseOperationLimit+776*256);
    budgets.beginFrame(false,1800,true,false);assert(budgets.operationLimit()==BaseOperationLimit);
    budgets.beginFrame(false,1800,false);assert(budgets.operationLimit()==BaseOperationLimit);
    budgets.beginFrame(false,SIZE_MAX,true);assert(budgets.operationLimit()==2*BaseOperationLimit);
    AdaptiveTimeBudget time;
    for(size_t count:{size_t(0),size_t(256),size_t(1222),size_t(4096),SIZE_MAX}){
        time.reset(count);
        assert(time.totalLimit>=AdaptiveTimeBudget::Total&&time.totalLimit<=AdaptiveTimeBudget::MaxTotal);
        assert(time.cheapLimit+AdaptiveTimeBudget::Heavy+AdaptiveTimeBudget::Build==time.totalLimit);
        time.finishReservedTurns(10000,20000);
        assert(time.cheapLimit==time.totalLimit-30000&&time.lent()==190000);
        const auto limit=time.cheapLimit;time.finishReservedTurns(0,0);assert(time.cheapLimit==limit);
    }
    time.reset();assert(time.cheapLimit==AdaptiveTimeBudget::Cheap);
    time.finishReservedTurns(UINT64_MAX,UINT64_MAX);assert(time.cheapLimit==0);
    time.reset(689);time.lendToBuild(483300,0,true);
    assert(time.totalLimit==AdaptiveTimeBudget::MaxTotal&&time.buildVertices()==AdaptiveTimeBudget::BuildVertexCap);
    time.reset(689);time.lendToBuild(483300,0,true,true);
    assert(time.totalLimit==AdaptiveTimeBudget::MaxTotal&&time.buildVertices()==AdaptiveTimeBudget::ColdPointBuildVertexCap);
    time.reset(689);
    assert(time.buildVertices()==16384&&time.buildVertexCap==AdaptiveTimeBudget::BuildVertexCap);
    for(size_t count:{size_t(0),size_t(256),size_t(632),size_t(4096),SIZE_MAX}){
        for(uint64_t ready:{uint64_t(0),uint64_t(200000),UINT64_MAX})for(uint64_t heavy:{uint64_t(0),uint64_t(70000),UINT64_MAX}){
            time.reset(count);const auto total=time.totalLimit;time.lendToBuild(ready,heavy);
            assert(time.buildLimit>=AdaptiveTimeBudget::Build&&time.buildLimit<=total/2);
            assert(time.buildVertices()>=16384&&time.buildVertices()<=131072);
            const auto build=time.buildLimit;
            time.finishReservedTurns(heavy,build);
            if(heavy<=total&&build<=total-heavy)assert(time.cheapLimit+heavy+build==total);
            else assert(!time.cheapLimit);
            time.lendToBuild(0,0);assert(time.buildLimit==build);
        }
    }

    NorthlightActorDeformation::Program program;program.major=3;program.positionRegister=0;program.inputs.push_back({0,0,0});
    NorthlightActorDeformation::Operation mov;mov.code=1;mov.destination=0x800f0000;mov.source[0].token=0x90e40000;
    NorthlightActorDeformation::Operation add;add.code=2;add.destination=0x80070000;add.source[0].token=0x80e40000;add.source[1].token=0xa0e40000;
    program.operations={mov,add};
    D3DVERTEXELEMENT9 decl[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
    auto mesh=std::make_shared<Mesh>();mesh->vertexCount=30;mesh->primitiveCount=10;mesh->indexed=false;mesh->topology=D3DPT_TRIANGLELIST;
    mesh->streams[0].stride=12;mesh->streams[0].bytes.resize(30*12);
    for(unsigned i=0;i<30;++i){float p[]={float(i%3),float(i%2),2};std::memcpy(mesh->streams[0].bytes.data()+12*i,p,12);}
    auto prepared=EnvelopeCache::prepareProgram(program,decl,2);assert(prepared);
    constexpr size_t Count=1222;
    std::vector<std::array<float,1024>> constants(Count);
    std::vector<Item> input(Count);
    for(size_t i=0;i<Count;++i){constants[i][0]=i<10?0:100+float(i);input[i].owner=mesh;input[i].prepared=prepared;input[i].constants=constants[i].data();}
    float inverse[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const auto warm=[&](Cache& cache){
        CrowdClock::step=0;cache.beginFrame();Budget budget;Bounds b;WorkInfo work;
        cache.buildEnclosed(*prepared,*mesh,mesh,constants[0].data(),inverse,budget,b);
        cache.beginFrame();budget={};assert(cache.calculateCheap(*prepared,*mesh,mesh,constants[0].data(),inverse,budget,b,work)==Status::Valid);
    };
    Cache baseline,current,reference,async;warm(baseline);warm(current);warm(reference);warm(async);
    auto expected=input;reference.beginFrame();auto ref=schedule(reference,expected,inverse);assert(ref.valid==Count);
    const auto same=[](const Bounds& a,const Bounds& b){return a.valid==b.valid&&
        !std::memcmp(a.low,b.low,sizeof a.low)&&!std::memcmp(a.high,b.high,sizeof a.high);};
#ifdef NORTHLIGHT_PROFILE_BUILD
    {
        Cache seeded;warm(seeded);
        std::vector<Item> packets(input.begin(),input.begin()+4);
        for(auto& packet:packets)packet.view=expected[0].bounds;
        packets[1].owner.reset();packets[2].prepared.reset();
        packets[3].view.low[0]=NAN;
        seeded.beginFrame();
        const auto totals=schedule(seeded,packets,inverse);
        assert(totals.seeded==1&&totals.valid==2&&totals.cheapVisited==1);
        assert(packets[0].bounds.valid&&!packets[1].bounds.valid&&!packets[2].bounds.valid);
        assert(same(packets[3].bounds,expected[3].bounds));
        for(unsigned axis=0;axis<3;++axis){
            assert(packets[0].bounds.low[axis]<=expected[0].bounds.low[axis]);
            assert(packets[0].bounds.high[axis]>=expected[0].bounds.high[axis]);
        }
    }
#endif
    // Charge enough per batched clock read to exhaust the fixed allowance.
    CrowdClock::step=5000;
    auto old=input;baseline.beginFrame();const auto before=schedule(baseline,old,inverse);
    auto updated=input;current.beginFrame(true,Count);const auto after=schedule(current,updated,inverse);
    assert(before.valid<Count&&after.valid==Count);
    assert(current.envelopeReadyMilliseconds()<4.1&&after.boundVertices==0);
    Worker worker;worker.items()=input;async.beginFrame(true,Count);assert(worker.start(async,inverse));const auto result=worker.finish();
    assert(!result.failed&&!result.cancelled&&result.totals.valid==Count);
    for(size_t i=0;i<Count;++i){
        assert(same(updated[i].bounds,expected[i].bounds));
        assert(same(worker.items()[i].bounds,expected[i].bounds));
    }
    // Same shared bounds feed all 18 cubes. Unknowns still draw on every face;
    // bounded off-light geometry must disappear without losing near casters.
    float matrices[6][16],center[3]={};
    for(unsigned f=0;f<6;++f)assert(NorthlightPointShadow::faceMatrix(center,.1f,12,f,matrices[f],256));
    const NorthlightPointShadow::FaceClip clip(matrices);
    const auto draws=[&](const auto& items){unsigned n=0;for(const auto& p:items){const auto& b=p.bounds;
        const unsigned mask=outsideSphere(b,center,12)?0:clip.mask(b.low,b.high,b.valid);
        for(unsigned f=0;f<6;++f)n+=bool(mask&(1u<<f));}return n*18;};
    const unsigned oldDraws=draws(old),newDraws=draws(updated);
    assert(newDraws==draws(expected)&&newDraws>0&&oldDraws>newDraws*50);
    // Log regression: cold sources stayed unbounded while cheap time sat idle.
    // Use distinct immutable meshes, not instances of one already-warm mesh.
    CrowdClock::step=0;
    constexpr size_t ColdCount=632,Vertices=768;
    std::vector<Item> coldInput(ColdCount);
    for(size_t i=0;i<ColdCount;++i){
        auto source=std::make_shared<Mesh>(*mesh);source->vertexCount=Vertices;source->primitiveCount=Vertices/3;
        source->streams[0].bytes.resize(Vertices*12);
        for(size_t v=0;v<Vertices;++v)std::memcpy(source->streams[0].bytes.data()+12*v,mesh->streams[0].bytes.data()+12*(v%30),12);
        coldInput[i].owner=source;coldInput[i].prepared=prepared;coldInput[i].constants=constants[i].data();
    }
    const auto coldRun=[&](bool adaptive,bool manyPointShadows=false){
        Cache cache;unsigned frames=0;uint64_t submissions=0;
        for(;frames<400;++frames){
            auto frame=coldInput;cache.beginFrame(false,adaptive?ColdCount:0,manyPointShadows,true,false,manyPointShadows);
            const auto result=schedule(cache,frame,inverse);submissions+=draws(frame);
            assert(result.boundVertices<=(manyPointShadows?AdaptiveTimeBudget::ColdPointBuildVertexCap:AdaptiveTimeBudget::BuildVertexCap));
            assert(result.boundOperations<=BaseOperationLimit);
            assert(cache.envelopeMilliseconds()<=(manyPointShadows?4.1:1.3));
            for(size_t i=0;i<ColdCount;++i)if(frame[i].bounds.valid)assert(same(frame[i].bounds,expected[i].bounds));
            if(result.valid==ColdCount)return std::make_pair(frames+1,submissions);
        }
        assert(false);return std::make_pair(frames,submissions);
    };
    const auto coldBefore=coldRun(false),coldAfter=coldRun(true),coldPoint=coldRun(true,true);
    // The ordinary-scene policy now lends unused time too; the historical
    // threefold ratio no longer describes this improved comparison baseline.
    assert(coldAfter.first<coldBefore.first&&coldAfter.second<coldBefore.second);
    assert(coldPoint.first<coldAfter.first&&coldPoint.second<coldAfter.second);
    std::printf("SHADOW_COLD_PASS packets=%zu baselineFrames=%u frames=%u pointFrames=%u baselineDraws=%llu draws=%llu pointDraws=%llu exactBounds=1\n",
        ColdCount,coldBefore.first,coldAfter.first,coldPoint.first,(unsigned long long)coldBefore.second,
        (unsigned long long)coldAfter.second,(unsigned long long)coldPoint.second);
    CrowdClock::step=100;
    const auto timedCold=coldRun(true);assert(timedCold.first<coldBefore.first);
    std::printf("SHADOW_COLD_CLOCK_PASS frames=%u timeCapMs=1.3 operationCap=262144 vertexCap=131072\n",timedCold.first);
    CrowdClock::step=5000;
    // Fresh transforms/camera, unknown programs and expired input must never
    // inherit a previous frame's valid result.
    constants[Count-1][0]=0;inverse[12]=1;
    auto changed=input;changed[3].prepared.reset();changed[4].owner.reset();current.beginFrame(true,Count);
    const auto changedTotals=schedule(current,changed,inverse);assert(changedTotals.valid==Count-2);
    assert(!changed[3].bounds.valid&&!changed[4].bounds.valid&&clip.mask(changed[3].bounds.low,changed[3].bounds.high,false)==63);
    assert(changed.back().bounds.valid&&!outsideSphere(changed.back().bounds,center,12));
    std::atomic<bool> cancel{true};auto cancelled=input;current.beginFrame(true,Count);
    assert(schedule(current,cancelled,inverse,&cancel).valid==0);
    for(const auto& p:cancelled)assert(!p.bounds.valid);
    std::printf("SHADOW_CROWD_PASS packets=%zu baselineValid=%u valid=%u baselineDraws=%u draws=%u asyncExact=1 currentPose=1 failOpen=1\n",Count,before.valid,after.valid,oldDraws,newDraws);
}
