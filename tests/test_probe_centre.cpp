// probe_centre.h (GIProbeAhead) and probe_atlas_layout.h: shared by the D3D9 proxy and the Vulkan layer.
#include "probe_centre.h"
#include "probe_atlas_layout.h"
#include "quality_settings.h"
#include "gi_solve_pool.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace NorthlightGI;
static bool close(float a,float b){return std::fabs(a-b)<1e-4f;}
int main(){
    // ahead = 0 is the eye, whatever the view.
    auto c=probeCentre(10,20,30,.6f,.8f,1.f,0);
    assert(c.x==10&&c.y==20&&c.z==30);
    // ahead moves along the horizontal view only; z never changes.
    c=probeCentre(10,20,30,.6f,.8f,1.f,10);
    assert(close(c.x,16)&&close(c.y,28)&&c.z==30);
    // An unnormalised view is normalised.
    c=probeCentre(0,0,5,3,4,1.f,5);
    assert(close(c.x,3)&&close(c.y,4)&&c.z==5);
    // The projection sign flips the direction.
    c=probeCentre(0,0,0,1,0,-1.f,8);
    assert(close(c.x,-8)&&close(c.y,0));
    // A view with no horizontal part (looking straight up) keeps the eye.
    c=probeCentre(1,2,3,0,0,1.f,48);
    assert(c.x==1&&c.y==2&&c.z==3);
    // Atlas shapes at GIDistance 36/76/156: the grid n is 2*dist/spacing rounded, atlas = max(n,14)+2.
    for(unsigned n:{10u,14u,26u,40u}){
        const auto l=probeLayoutFor(n);
        assert(l.atlas==std::max(n,ProbeGridNz)+2);
        const unsigned a=l.atlas;
        for(unsigned i=0;i<ProbeAtlasChannels;++i){
            const auto s=probeChannelSize(a,i,2);
            assert(s.width==a*a&&s.height==(i==3?a*6:a)*2);
        }
        const auto p=probePreviousSize(a,2);
        assert(p.width==a*a*3&&p.height==a*2);
    }
    // GIDistance -> grid n -> atlas (D3D9 and the layer both go through these): 36/76/156 give 10/20/40 cells and 16/22/42 atlas.
    {
        const unsigned distances[]={36,76,156,0,500},grid[]={10,20,40,10,40},atlas[]={16,22,42,16,42};
        for(unsigned i=0;i<5;++i){
            NorthlightQuality::Settings q;q.giDistance=distances[i];
            const unsigned n=NorthlightQuality::giProbeGrid(q);
            assert(n==grid[i]&&probeLayoutFor(n).atlas==atlas[i]&&validProbeLayout(probeLayoutFor(n)));
        }
    }
    // The window is anchored to the 8-yard cell of the centre: it steps only when the centre crosses a cell, one cell at a time.
    {
        assert(configureProbeLayout(probeLayoutFor(20)));
        const Vec3 a=probeWindowOrigin({100.f,100.f,50.f});
        for(float dx:{0.f,1.f,3.9f}){const Vec3 b=probeWindowOrigin({100.f+dx,100.f,50.f});assert(b.x==a.x&&b.y==a.y&&b.z==a.z);}
        const Vec3 c=probeWindowOrigin({104.f,100.f,50.f});
        assert(c.x==a.x+8&&c.y==a.y&&c.z==a.z);
        // GIProbeAhead moves the centre ahead of the eye, so the window leads the camera by that distance.
        const auto ahead=probeCentre(100,100,50,1,0,1.f,16);
        const Vec3 d=probeWindowOrigin({ahead.x,ahead.y,ahead.z});
        assert(d.x==a.x+16&&d.y==a.y);
    }
    // The solve order visits every window probe exactly once, nearest corners first.
    const auto order=probeSolveOrder({100.f,100.f,50.f});
    {
        std::vector<char> seen(probeLayout().count(),0);
        for(const auto i:order){assert(i<seen.size()&&!seen[i]);seen[i]=1;}
        assert(order.size()==probeLayout().count());
    }
    // GIThreads: the prefetching pool solves exactly what the serial loop solves, in the same cache order, at 1 and 4 threads.
    {
        const Vec3 origin=probeWindowOrigin({100.f,100.f,50.f});
        const auto solve=[](ProbeGridKey key,Vec3 p){
            Probe probe;probe.position=p;probe.valid=(probeSeed(key)&3u)!=0;probe.samples=probeSeed(key);
            probe.maxDistance=float(probeSeed(key)%977u);return probe;};
        const auto run=[&](unsigned threads){
            ProbeCache cache;
            std::unique_ptr<SolvePool> pool;
            if(threads>1)pool=std::make_unique<SolvePool>(threads-1,[]{});
            std::array<Probe,8> prefetched;unsigned mask=0;
            std::vector<unsigned> samples;
            for(unsigned cursor=0;cursor<order.size();++cursor){
                if(cursor%8==0&&pool)mask=prefetchProbeGroup(*pool,cache,origin,order,cursor,solve,prefetched);
                ProbeGridKey key;
                if(!probeGridKey(probeWindowPosition(origin,order[cursor]),key))continue;
                bool valid=false;
                if(!cache.touchValidity(key,valid)){
                    const Probe probe=pool&&(mask&(1u<<(cursor%8)))?prefetched[cursor%8]:solve(key,probeWindowPosition(origin,order[cursor]));
                    cache.putMissing(key,probe);valid=probe.valid;
                }
                samples.push_back(valid?1u:0u);
            }
            for(const auto& entry:cache.atlas())samples.push_back(entry.occupied?entry.probe.samples:0u);
            return samples;
        };
        const auto serial=run(1);
        assert(!serial.empty()&&run(4)==serial&&run(2)==serial);
    }
    std::puts("probe centre and atlas layout ok");
}
