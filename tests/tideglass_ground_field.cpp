#include "d3d11_liquid_tiles.h"
#include "../src/world/water_liquid_tiles.h"
#include "tideglass_ground_field.h"
#include "host_ground.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>

using NorthlightTideglass::GroundField;
using NorthlightTideglass::GroundFieldOptions;

namespace {
float cellAt(const std::vector<float> &values,const float *origin,float x,float y,unsigned stride,unsigned channel,float spacing=GroundMap::kCellSize){
    const unsigned column=unsigned((x-origin[0])/spacing),row=unsigned((y-origin[1])/spacing);
    assert(column<unsigned(GroundMap::kCells)&&row<unsigned(GroundMap::kCells));
    return values[(row*GroundMap::kCells+column)*stride+channel];
}

// Terrain at z=1 with a model's floor at z=3 above it.
std::shared_ptr<const NorthlightGI::BVH> landWithPlatform(){
    using namespace NorthlightGI;
    WorldScene scene;
    for(const bool terrain:{true,false}){
        WorldMaterial material;material.terrain=terrain;
        const auto first=unsigned(scene.vertices.size()),index=unsigned(scene.materials.size());
        scene.materials.push_back(material);
        const float reach=terrain?60.f:6.f,z=terrain?1.f:3.f;
        for(const auto &corner:{Vec3{-reach,-reach,z},Vec3{reach,-reach,z},Vec3{reach,reach,z},Vec3{-reach,reach,z}})
            scene.vertices.push_back({corner,{0,0,1}});
        scene.triangles.push_back({first,first+1,first+2,index});
        scene.triangles.push_back({first,first+2,first+3,index});
    }
    auto tree=std::make_shared<BVH>();
    std::string error;
    assert(tree->build(std::move(scene),error));
    return tree;
}

template<class Tiles> void check(const char *name){
    using Field=GroundField<Tiles>;
    // A lava pool at z=5 over a bed that climbs out of it.
    auto cells=std::make_shared<typename Tiles::Region>();
    typename Tiles::Cell bank{};bank.w=4;bank.h=8;bank.n=1;bank.kind=2;bank.mask=UINT32_MAX;bank.surface[0]=5;
    for(unsigned row=0;row<9;++row)for(unsigned column=0;column<9;++column){
        bank.floor[row*17+column]=2.f*column;
        if(row<8&&column<8)bank.floor[row*17+9+column]=2.f*column+1;
    }
    (*cells)[32*64+32][0].terrain.push_back(bank);
    const typename Tiles::Window window{cells},none{};
    const float camera[]={-16.f,-12.f,8.f};

    const auto key=Field::keyAt("shore",camera,window,{});
    const auto close=Field::build(key,{});
    assert(close.liquid);
    const auto host=Field::build(key,{false,true,true,true});
    WaterHostGround input{1,GroundMap::kCells,{host.origin[0],host.origin[1]},host.nearby,host.range,
                          host.bed.data(),host.shore.data(),host.rawLiquid.data()};
    assert(!host.nonWater.empty() && host.nonWater==close.nonWater);
    auto map=std::make_unique<GroundMap>(input,host.nonWater.data());
    const auto snapshot=map->Snapshot();
    assert(snapshot->Valid()&&snapshot->NearbyWaterKnown());
    assert(std::equal(host.bed.begin(),host.bed.end(),snapshot->PackedTexture()));
    for(unsigned i=0;i<host.rawLiquid.size();++i){
        assert(snapshot->LiquidHeights()[i]==host.rawLiquid[i]);
        assert(snapshot->ShoreDistances()[i]==host.shore[2*i]);
        assert(snapshot->LandDistances()[i]==host.shore[2*i+1]);
    }
    auto filtered=host.bed;
    GroundMap::FilterCaustics(filtered.data(),snapshot->NonWater(),GroundMap::kCells*GroundMap::kCells);
    assert(cellAt(host.bed,host.origin,-16,-4,4,3)>0 && cellAt(filtered,host.origin,-16,-4,4,3)==0);
    assert(std::equal(host.bed.begin(),host.bed.end(),snapshot->PackedTexture()));
    const float floor=cellAt(close.bed,close.origin,-16,-4,4,0);
    assert(floor>1&&floor<3&&cellAt(close.bed,close.origin,-16,-4,4,1)==1&&cellAt(close.bed,close.origin,-16,-4,4,2)==5);
    assert(cellAt(close.shore,close.origin,-16,-4,2,0)>4&&cellAt(close.shore,close.origin,-16,-24,2,0)<.2f);
    assert(cellAt(close.shore,close.origin,-16,-24,2,1)>4);
    const auto distant=Field::build(key,{true,false,false});
    assert(distant.liquid&&distant.shore.empty()&&cellAt(distant.bed,distant.origin,-16,-24,4,3,4*GroundMap::kCellSize)>4);

    // Dry land has heights of its own, but no water level.
    const float inland[]={2.f,2.f,8.f};
    const auto dry=Field::keyAt("land",inland,none,landWithPlatform());
    assert(!Field::build(dry,{}).liquid);
    const auto land=Field::build(dry,{false,true,true});
    assert(land.ground&&!land.liquid);
    assert(std::fabs(cellAt(land.bed,land.origin,0,0,4,0)-1.f)<.01f&&cellAt(land.bed,land.origin,0,0,4,3)==0);
    assert(!Field::build(Field::keyAt("land",inland,none,{}),{false,true,true}).ground);

    Field field;
    unsigned published=0;
    const auto settle=[&](const typename Field::Key &wanted){
        const unsigned before=published;
        for(int i=0;i<4000&&published==before;++i){
            field.update(wanted,{},nullptr,[&](const typename Field::Data &data){++published;return data.liquid;});
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return published!=before;
    };
    assert(!field.covers(key)&&settle(key)&&field.covers(key));
    auto moved=key;moved.x+=3;assert(field.covers(moved));
    moved.x+=1;assert(!field.covers(moved));
    auto elsewhere=key;elsewhere.map="land";assert(!field.covers(elsewhere));
    auto reloaded=key;reloaded.tile.cells=std::make_shared<typename Tiles::Region>(*cells);
    assert(!field.covers(reloaded)&&field.reaches(reloaded)&&!field.settled(reloaded));
    assert(settle(reloaded)&&field.covers(reloaded)&&field.settled(reloaded));

    field.invalidate();
    assert(!field.covers(reloaded)&&!field.settled(reloaded));
    assert(settle(reloaded)&&field.covers(reloaded));

    // Only slime that lies on the terrain has a bank.
    assert(!close.slime);
    auto pools=std::make_shared<typename Tiles::Region>();
    typename Tiles::WmoCell pool{};pool.kind=3;pool.bottom=-10;
    const float corners[4][3]={{-30,-20,5},{-1,-20,5},{-30,-1,5},{-1,-1,5}};
    std::copy_n(&corners[0][0],12,&pool.corners[0][0]);
    (*pools)[32*64+32][0].indoors.push_back(pool);
    const auto indoor=Field::build(Field::keyAt("shore",camera,typename Tiles::Window{pools},{}),{false,true,true});
    assert(indoor.liquid&&!indoor.ground&&!indoor.slime);
    // A slime pool next to regular water must not light the same dock.
    pool.kind=1;
    for(auto &corner:pool.corners) corner[1]-=22;
    (*pools)[32*64+32][0].indoors.push_back(pool);
    auto mixed=Field::build(Field::keyAt("shore",camera,typename Tiles::Window{pools},{}),{});
    assert(!mixed.nonWater.empty());
    const float trust=cellAt(mixed.bed,mixed.origin,-16,-26,4,3);
    assert(trust>0 && cellAt(mixed.bed,mixed.origin,-16,-4,4,3)>0);
    GroundMap::FilterCaustics(mixed.bed.data(),mixed.nonWater.data(),GroundMap::kCells*GroundMap::kCells);
    assert(cellAt(mixed.bed,mixed.origin,-16,-26,4,3)==trust && cellAt(mixed.bed,mixed.origin,-16,-4,4,3)==0);
    (*pools)[32*64+32][0].indoors.erase((*pools)[32*64+32][0].indoors.begin());
    assert(Field::build(Field::keyAt("shore",camera,typename Tiles::Window{pools},{}),{}).nonWater.empty());
    (*pools)[32*64+32][0].indoors.clear();bank.kind=3;
    (*pools)[32*64+32][0].terrain.push_back(bank);
    assert(Field::build(Field::keyAt("shore",camera,typename Tiles::Window{pools},{}),{false,true,true}).slime);
    std::printf("%s ground field passed\n",name);
}
}

int main(){
    float rows[96][4]{};
    const float origin[]={-76.8f,12.f};
    NorthlightTideglass::groundFieldRows(rows,origin,false);
    assert(rows[26][0]==-76.8f&&rows[26][1]==12.f&&rows[26][2]==1/GroundMap::kArea&&rows[26][3]==0);
    assert(rows[27][0]==1.f/1024&&std::fabs(rows[27][1]-.15f)<1e-6f&&rows[31][2]==0);
    NorthlightTideglass::groundFieldRows(rows,origin);assert(rows[31][2]==1);
    static_assert(std::is_same_v<nl11::LiquidTiles,NorthlightLiquidArchive::LiquidTiles>);
    check<NorthlightLiquidArchive::LiquidTiles>("D3D9, D3D11 and Vulkan layer");
}
