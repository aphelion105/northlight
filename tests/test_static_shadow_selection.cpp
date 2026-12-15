#include "static_shadow_scene.cpp"
#include "world_math.h"
#include "flight_shadow.h"
#include "regional_shadow_range.h"
#include "caster_texture_layout.h"
#include "caster_coverage.h"

// Dense city geometry, in texels. The opaque and alpha images share a
// finite budget. No draw may use an index outside the float-exact range.
namespace {
using NorthlightCasterTextures::Layout;
constexpr Layout opaque{1024,2048*1024};
static_assert(opaque.fits(902144,944658*3));
static_assert(!opaque.fits(944658*3,0));
static_assert(!opaque.fits(1394688,1531917*3));
static_assert(Layout{1024,2048*1024,48u<<20,32u<<20}.fits(1394688,1531917*3));
static_assert(!Layout{1024,2048*1024,48u<<20,49u<<20}.fits(1394688,1531917*3));
static_assert(!Layout{1024,2048*1024,48u<<20,0}.fits(1,8u*1024*1024+1));
static_assert(Layout{4,8}.fits(4,16));
static_assert(!Layout{4,8}.fits(4,17));
static_assert(!Layout{4,8}.fits(5,1));
static_assert(!Layout{1,1u<<25}.fits((1u<<24)+1,0));
}
#include <cassert>
#include <cstdio>
#include <limits>

// Frozen pre-optimization arithmetic: request preparation must never change
// near retention, source order, degenerate directions or a boundary decision.
static bool reference(const StaticShadow::Request& r,StaticShadow::Vec3 low,StaticShadow::Vec3 high,float margin=96.f){
    using namespace NorthlightGI;
    Vec3 center=(low+high)*.5f,extent=(high-low)*.5f,delta=center-r.center;
    if(std::fabs(delta.x)<=288+margin+extent.x&&std::fabs(delta.y)<=288+margin+extent.y&&std::fabs(delta.z)<=320+margin+extent.z)return true;
    for(unsigned i=0;i<2;++i)if(r.active[i]){
        Vec3 d=normalized(r.directions[i]);if(dot(d,d)<.5f)continue;
        Vec3 ref=std::fabs(d.z)>.95f?Vec3(0,1,0):Vec3(0,0,1);
        Vec3 right=normalized(cross(d,ref)),up=cross(right,d);
        auto overlaps=[&](Vec3 a,float reach){float projected=std::fabs(a.x)*extent.x+std::fabs(a.y)*extent.y+std::fabs(a.z)*extent.z;return std::fabs(dot(delta,a))<=reach+margin+projected;};
        if(overlaps(right,360)&&overlaps(up,360)&&overlaps(d,640))return true;
    }
    return false;
}
struct Box {StaticShadow::Vec3 low,high;};
static uint32_t seed=20261022;
static float randomFloat(float span){seed=seed*1664525u+1013904223u;return (float(seed>>8)/16777216.f-.5f)*span;}
static volatile size_t checksum=0;
static void flight(){
    using namespace NorthlightGI;namespace FS=NorthlightFlightShadow;
    WorldScene scene;scene.vertices={{{-100,-100,200},{0,0,1},0,0},{{100,-100,200},{0,0,1},0,0},{{0,100,240},{0,0,1},0,0}};scene.triangles={{0,1,2,0}};
    assert(std::fabs(FS::ground(scene,{0,0,1000})-220)<1e-5f);
    assert(!std::isfinite(FS::ground(scene,{500,0,1000})));
    assert(!std::isfinite(FS::ground(scene,{0,0,100})));
    for(float altitude:{0.f,100.f,128.f,200.f,400.f,800.f,1600.f}){
        Vec3 pivot(5833,496,220+altitude);const auto fit=FS::coverage(pivot,220,4096);
        assert(fit.radius>=288&&fit.radius<=768);
        if(altitude<=128){assert(fit.center.z==pivot.z&&fit.radius==288);continue;}
        assert(fit.center.z==348);
        for(Vec3 direction:{Vec3(0,0,1),normalized(Vec3(.6f,.6f,.2f)),normalized(Vec3(.4f,.2f,.89f))}){
            float matrix[16];NorthlightWorldMath::shadowMatrix(fit.center,direction,fit.radius,matrix);
            const Vec3 receiver(pivot.x,pivot.y,220);
            const float x=receiver.x*matrix[0]+receiver.y*matrix[4]+receiver.z*matrix[8]+matrix[12];
            const float y=receiver.x*matrix[1]+receiver.y*matrix[5]+receiver.z*matrix[9]+matrix[13];
            const float z=receiver.x*matrix[2]+receiver.y*matrix[6]+receiver.z*matrix[10]+matrix[14];
            assert(std::max(std::fabs(x),std::fabs(y))<.88f&&z>0&&z<1);
            StaticShadow::Request request;request.center=pivot;request.directions[0]=direction;request.groundOffset=pivot.z-fit.center.z;request.farRadius=fit.radius;
            assert(StaticShadow::selected(request,receiver,receiver,0));
        }
        const auto pressure=FS::coverage(pivot,220,1120);assert(FS::terrainReach(pressure.radius)<=1120);
    }
    assert(FS::coverage({0,0,400},0,4096,576).radius==576); // Scale hold.
    assert(FS::coverage({0,0,100},0,4096,768).radius==288); // Landing restores the original scale.
    assert(!NorthlightRegionalShadow::selected({}, {1300,-1400,0},{1400,-1300,20}));
    assert(NorthlightRegionalShadow::selected({}, {1300,-1400,0},{1400,-1300,20},1792));
    StaticShadow::Request old;old.center={0,0,1400};old.directions[0]={0,0,1};
    assert(!StaticShadow::selected(old,{-10,-10,0},{10,10,20},0));
    old.groundOffset=1272;old.farRadius=768;assert(StaticShadow::selected(old,{-10,-10,0},{10,10,20},0));
    std::puts("PASS flight coverage: terrain-derived height, altitude 0..1600, pressure, landing, static caster admission");
}
static void checkCasterCoverage(){
    using namespace NorthlightGI;
    using NorthlightCasterCoverage::Atlas;
    const std::vector<std::string> files{"coverage.fg3"};
    WorldScene full,depth;
    const Vec3 lo{-1,-1,-1},hi{2,2,2};
    std::string error;
    assert(loadInstancedScenes(files,".",lo,hi,full,error,15));
    Atlas coverage(36);
    assert(loadDepthCasters(files,".",lo,hi,depth,error,15,{},coverage.projection()));
    assert(depth.materials.size()==1&&depth.materials[0].wmo&&depth.materials[0].texels().empty());
    assert(depth.vertices.size()==4&&depth.vertices.size()==full.vertices.size());
    assert(depth.triangles.size()==2&&depth.triangles.size()==full.triangles.size());
    for(size_t i=0;i<depth.vertices.size();++i)
        assert(!std::memcmp(&depth.vertices[i],&full.vertices[i],sizeof(WorldVertex)));
    for(size_t i=0;i<depth.triangles.size();++i)
        assert(!std::memcmp(&depth.triangles[i],&full.triangles[i],sizeof(WorldTriangle)));
    assert(coverage.planes.size()==1&&coverage.planes[0].width==257&&coverage.planes[0].height==1);
    assert(coverage.words.size()==9&&coverage.words.back()==1);
    const auto& m=full.materials[0];
    for(unsigned i=0;i<m.width;++i){
        const bool draws=float(m.texels()[i*4+3])/255.f>=m.alphaCutoff;
        assert(draws==bool(coverage.words[i/32]&(uint32_t(1)<<(i%32))));
    }
    Atlas limited(35);
    assert(!loadDepthCasters(files,".",lo,hi,full,error,15,{},limited.projection()));
    assert(limited.overBudget&&limited.words.empty()&&full.materials[0].texels().size()==257*4);
    WorldMaterial opaque;
    assert(coverage.append(1,opaque,error)&&coverage.planes.back().width==0);
    opaque.width=opaque.height=1;
    assert(!coverage.append(2,opaque,error));
    opaque.alphaCutoff=0;
    assert(coverage.append(2,opaque,error)&&coverage.words.size()==9);
    std::puts("PASS exact depth coverage, shared faces, partial words and budget rejection");
}
int main(){
    checkCasterCoverage();
    flight();
    using namespace StaticShadow;
    // Every corner of the expanded cache, at every light elevation, fits the
    // terrain volume even after the complete orbit/publication displacement.
    static_assert(NorthlightShadowCascades::NearRadius==48.f);
    for(unsigned elevation=0;elevation<=90;++elevation){
        const float angle=elevation*3.14159265f/180;
        auto frame=NorthlightWorldMath::shadowFrame({},Vec3(std::cos(angle),0,std::sin(angle)),NorthlightShadowCascades::FarRadius);
        for(float x:{-360.f,360.f})for(float y:{-360.f,360.f})for(float z:{-640.f,640.f}){
            const auto p=frame.x*x+frame.y*y+frame.z*z;
            assert(std::max({std::fabs(p.x),std::fabs(p.y),std::fabs(p.z)})+240<NorthlightShadowCascades::TerrainRadius);
            Request request;request.directions[0]=frame.z;request.active[0]=true;
            assert(SelectionVolume(request).contains(p,p,.001f));
        }
    }
    const Vec3 special[]={{0,0,0},{0,0,1},{0,0,-1},{1,0,0},{0,1,0},{.1f,.1f,.95f},{.1f,.1f,.9500001f},{1e-30f,0,0},{1,0,.035f}};
    size_t compared=0;
    for(unsigned request=0;request<1024;++request){
        Request r;r.center={randomFloat(40000),randomFloat(40000),randomFloat(2000)};
        for(unsigned s=0;s<2;++s){r.active[s]=(request>>(s*2))&1;r.directions[s]=request%3?special[(request+s)%9]:Vec3(randomFloat(2),randomFloat(2),randomFloat(2));}
        SelectionVolume volume(r);
        for(unsigned box=0;box<256;++box){
            Vec3 center=r.center+Vec3(randomFloat(3000),randomFloat(3000),randomFloat(2000));
            Vec3 extent(std::fabs(randomFloat(1200)),std::fabs(randomFloat(1200)),std::fabs(randomFloat(800)));
            float margin=box%5?96.f:randomFloat(250);
            if(box<24){extent={};center=r.center;const unsigned axis=box%3;const float edge=axis==2?320.f+margin:288.f+margin;const float value=box&1?std::nextafter(edge,INFINITY):edge;if(axis==0)center.x+=value;else if(axis==1)center.y+=value;else center.z+=value;}
            const Vec3 low=center-extent,high=center+extent;
            const bool expected=reference(r,low,high,margin);
            assert(selected(r,low,high,margin)==expected);
            assert(volume.contains(low,high,margin)==expected);++compared;
        }
    }
    // Reconstructed request volumes cannot retain a previous light, map or center.
    Request r;r.directions[0]={1,0,.035f};assert(SelectionVolume(r).contains({700,-2,15},{710,2,45}));
    r.directions[0]={0,1,.035f};assert(!SelectionVolume(r).contains({700,-2,15},{710,2,45}));
    r.active[0]=false;assert(!SelectionVolume(r).contains({700,-2,15},{710,2,45}));
    r.center={705,0,20};assert(SelectionVolume(r).contains({700,-2,15},{710,2,45}));
    std::vector<Box> boxes(4096);
    for(auto& b:boxes){Vec3 center(randomFloat(2200),randomFloat(2200),randomFloat(1400));Vec3 extent(std::fabs(randomFloat(120)),std::fabs(randomFloat(120)),std::fabs(randomFloat(80)));b={center-extent,center+extent};}
    r.center={};r.directions[0]={1,.37f,.035f};r.directions[1]={-.3f,1,.6f};r.active[0]=r.active[1]=true;
    std::vector<double> legacy,prepared;size_t expected=0,actual=0;
    for(unsigned round=0;round<10;++round){
        auto measure=[&](bool reuse){const auto start=std::chrono::steady_clock::now();size_t accepted=0;
            for(unsigned request=0;request<128;++request){SelectionVolume volume(r);for(const auto& b:boxes)accepted+=reuse?volume.contains(b.low,b.high):reference(r,b.low,b.high);}
            checksum+=accepted;const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            if(reuse){actual=accepted;prepared.push_back(ms);}else{expected=accepted;legacy.push_back(ms);}};
        if(round&1){measure(true);measure(false);}else{measure(false);measure(true);}assert(actual==expected);
    }
    std::sort(legacy.begin(),legacy.end());std::sort(prepared.begin(),prepared.end());
    std::printf("PASS static selection compared=%zu benchmarkQueries=%zu accepted=%zu baselineMedianMs=%.6f preparedMedianMs=%.6f speedup=%.4f\n",compared,boxes.size()*128,actual,legacy[5],prepared[5],legacy[5]/prepared[5]);
}
