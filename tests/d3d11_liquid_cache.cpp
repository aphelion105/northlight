#include "d3d11_liquid_tiles.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include "windows_timer_period.h"  // µs sleep_for on Windows

using nl11::LiquidTiles;

static LiquidTiles::Height waitForTile(LiquidTiles &cache,const char *map,float x,float y,float z,float &depth) {
    const float eye[]={x,y,z};
    for (int i=0;i<2000;++i) {
        cache.sample(map,eye,depth);
        if (cache.window.cells) return cache.window.sample(x,y,z,true);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::abort();
}

int main(int argc,char **argv) {
    assert(argc==3);
    LiquidTiles cache;
    float depth=0;
    assert(cache.open(argv[1]));
    const auto wet=waitForTile(cache,"Fixture",-2+25.f/12,1-25.f/12,100,depth);
    assert(wet.kind==3 && wet.wmo && !wet.floorKnown && std::abs(wet.surface-102)<.002f);
    assert(std::abs(depth-2)<.002f);
    assert(waitForTile(cache,"fixture",-1,0,95,depth).kind==3);
    assert(waitForTile(cache,"fixture",-1,0,92,depth).kind==0);
    assert(waitForTile(cache,"fixture",-1,0,105,depth).kind==0);
    assert(waitForTile(cache,"fixture",0,-5,98,depth).kind==0);
    assert(waitForTile(cache,"fixture",15,0,100,depth).kind==1);
    assert(waitForTile(cache,"fixture",29,0,100,depth).kind==1);
    assert(waitForTile(cache,"fixture",43,0,100,depth).kind==0);
    assert(waitForTile(cache,"instance",0,0,100,depth).kind==3);
    const auto ocean=waitForTile(cache,"styles",1,6,10,depth);
    const auto river=waitForTile(cache,"styles",1,1,10,depth);
    assert(ocean.kind==1 && ocean.style==1 && river.kind==1 && river.style==2);

    assert(cache.open(argv[2]));
    const auto terrain=waitForTile(cache,"fixture",1,1,10,depth);
    assert(terrain.kind==1 && !terrain.style && !terrain.wmo && terrain.floorKnown && terrain.floor==5 && terrain.surface==15 && depth==5);
    std::puts("D3D11 liquid cache passed WMO placement, dry cells, submerged depth and NLLIQ11 compatibility");
}
