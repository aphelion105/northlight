#pragma once
#include "tideglass_rain_packets.h"
#include "tideglass_ground_field.h"
#include "water_liquid_tiles.h"
#include "tideglass_x64_inputs.h"
#include "tracked_buffers.h"

namespace NorthlightTideglass {
class SurfaceInputs {
    using Tiles=NorthlightLiquidArchive::LiquidTiles;
    using Field=GroundField<Tiles>;
    Tiles tiles;
    std::future<Tiles> opening;
    bool started=false;
    Field field;
    Field::Data resident;
    inline static std::atomic<uint64_t> nextRevision{1};
    uint64_t revision=0;
    NorthlightTideglassX64::Contacts contacts;
    RainPackets rain;
    std::vector<float> roots;
    std::vector<WaterSplash> drops;
    std::vector<RainVertex> vertices;
    std::string map;
    void select(const std::string& name){
        if(name==map)return;
        map=name;contacts.reset();rain.reset();field.invalidate();resident={};revision=0;
    }
public:
    void reset(){select({});}
    bool observe(IDirect3DVertexBuffer9* buffer,unsigned offset,unsigned count,float age,const std::string& name){
        if(name.empty()||!(age>=0&&age<60))return false;
        select(name);
        if(offset||!NorthlightTrackedBuffers::rainUpload(buffer,count,vertices)){
            RainVertex tri[3];
            if(!NorthlightReplayCopies::copy(buffer,offset,sizeof tri,tri))return false;
            if(!rainTriangle(tri))return false;
            vertices.resize(3*count);
            if(!NorthlightReplayCopies::copy(buffer,offset,UINT(vertices.size()*sizeof(RainVertex)),vertices.data()))return false;
        }
        return rain.capture(vertices.data(),count,GetTickCount64()*.001,age);
    }
    template<class World> void supply(World& world,WaterHostWorldFrame& out,const std::filesystem::path& directory){
        select(world.tideglassMap());
        auto& v=out.values;
        auto* eye=v.cameraPosition;
        const auto now=GetTickCount64();
        rain.sample(now*.001,eye,drops);
        v.splashes=drops.data();v.splashCount=int(drops.size());v.splashReach=drops.empty()?0:kWaterSplashReach;
        if(!started){
            started=true;
            try {opening=std::async(std::launch::async,[directory]{
                Tiles archive;archive.open(directory/"northlight-liquids-d3d11.bin");return archive;
            });}catch(const std::system_error&){}
        }
        if(opening.valid()){
            if(opening.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
            try {tiles=opening.get();}catch(const std::exception&){return;}
        }
        float depth=0;
        tiles.sample(map,eye,depth);
        if(!tiles.window.cells)return;
        float camera[3]{};
        auto key=Field::keyAt(map,eye,tiles.window,world.tideglassTerrain(camera));
        field.update(key,{false,true,true,true,true},nullptr,[&](Field::Data& data){
            if(!data.liquid||data.shore.empty()||data.rawLiquid.empty())return false;
            resident=std::move(data);revision=nextRevision.fetch_add(1);return true;
        });
        if(field.covers(key)){
            auto& g=out.ground;
            g.revision=revision;g.side=GroundMap::kCells;g.nearby=resident.nearby;g.range=resident.range;
            std::copy_n(resident.origin,2,g.origin);
            g.bed=resident.bed.data();g.shore=resident.shore.data();g.liquid=resident.rawLiquid.data();
            out.nonWater=resident.nonWater.empty()?nullptr:resident.nonWater.data();
            out.swash=field.coversShore(key)&&!resident.swash.empty()?resident.swash.data():nullptr;
        }
        world.tideglassRoots(roots);
        contacts.sampleWindow(roots.data(),roots.size()/3,eye,unsigned(now),tiles.window);
        v.moverCount=contacts.movers(WaterHostLiquidWater,v.movers);
    }
};
}
