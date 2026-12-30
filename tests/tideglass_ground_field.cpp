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
    assert(distant.swash.empty() && close.swash.empty() && host.swash.empty());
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
    assert(field.coversShore(key));
    auto otherFloor=key;otherFloor.z+=1;
    auto otherTerrain=key;otherTerrain.scene=landWithPlatform();
    assert(field.covers(otherFloor)&&!field.coversShore(otherFloor));
    assert(field.covers(otherTerrain)&&!field.coversShore(otherTerrain));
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

    // The fine shore field is independent of the renderer.
    {
        auto makeFlatCell=[](uint8_t kind,uint8_t u,uint8_t v,uint8_t w,uint8_t h,float floorZ,float surfaceZ){
            typename Tiles::Cell c{};
            c.kind=kind;c.u=u;c.v=v;c.w=w;c.h=h;c.n=1;
            c.mask=(w*h==64)?UINT64_MAX:((uint64_t(1)<<(w*h))-1);
            c.surface[0]=surfaceZ;
            for(unsigned row=0;row<9;++row)for(unsigned col=0;col<9;++col){
                c.floor[row*17+col]=floorZ;
                if(row<8&&col<8)c.floor[row*17+9+col]=floorZ;
            }
            return c;
        };

        // 1. Conflict flagging in Window::sample without changing default lookup:
        //    overlapping water at z=5 and z=11 in both orders, including tie at wz=8,
        //    plus lava/slime + water in both orders.
        for(const bool swapOrder:{false,true}){
            auto r=std::make_shared<typename Tiles::Region>();
            auto a=makeFlatCell(1,0,0,4,4,2.f,5.f);
            auto b=makeFlatCell(1,0,0,4,4,2.f,11.f);
            (*r)[32*64+32][0].terrain.push_back(swapOrder?b:a);
            (*r)[32*64+32][0].terrain.push_back(swapOrder?a:b);
            const typename Tiles::Window w{r};
            // Tie at wz=8 (|5-8| == |11-8| == 3): default lookup keeps first layer; conflict is always true.
            bool conflict=false;
            const auto defTie=w.sample(-6.f,-6.f,8.f);
            const auto chkTie=w.sample(-6.f,-6.f,8.f,false,&conflict);
            assert(defTie.kind==1 && defTie.surface==(swapOrder?11.f:5.f));
            assert(chkTie.kind==defTie.kind && chkTie.surface==defTie.surface && conflict);
            // Non-tie at wz=6: closer layer (5.0) wins in both orders; conflict is still true.
            conflict=false;
            const auto defNear=w.sample(-6.f,-6.f,6.f);
            const auto chkNear=w.sample(-6.f,-6.f,6.f,false,&conflict);
            assert(defNear.kind==1 && defNear.surface==5.f);
            assert(chkNear.kind==defNear.kind && chkNear.surface==defNear.surface && conflict);
        }
        for(const uint8_t otherKind:{uint8_t(2),uint8_t(3)}){
            for(const bool swapOrder:{false,true}){
                auto r=std::make_shared<typename Tiles::Region>();
                auto waterCell=makeFlatCell(1,0,0,4,4,2.f,5.f);
                auto otherCell=makeFlatCell(otherKind,0,0,4,4,2.f,20.f);
                (*r)[32*64+32][0].terrain.push_back(swapOrder?otherCell:waterCell);
                (*r)[32*64+32][0].terrain.push_back(swapOrder?waterCell:otherCell);
                const typename Tiles::Window w{r};
                bool conflict=false;
                const auto def=w.sample(-6.f,-6.f,6.f);
                const auto chk=w.sample(-6.f,-6.f,6.f,false,&conflict);
                // Water is closer to wz=6 so kind==1, yet conflict must still be flagged.
                assert(def.kind==1 && chk.kind==1 && conflict);
            }
        }
        {
            auto r=std::make_shared<typename Tiles::Region>();
            (*r)[32*64+32][0].terrain.push_back(makeFlatCell(1,0,0,4,4,2.f,5.f));
            const typename Tiles::Window w{r};
            bool conflict=true;
            const auto chk=w.sample(-6.f,-6.f,6.f,false,&conflict);
            assert(chk.kind==1 && !conflict);
        }

        // 2. Zero-trust dry beach within 3 yd vs beyond-cap flat shelf at same elevation,
        //    plus barrier above run-up limit, and preservation of sShore.rg.
        {
            // Water in u=[0..3] (wy in [0..-12.5]), dry flat shelf at z=5.1 in u=[3..8] (wy in [-12.5..-33.3]).
            // Water bed at z=4.0 for col<3, flat shelf z=5.1 for col>=3.
            auto r=std::make_shared<typename Tiles::Region>();
            typename Tiles::Cell beach{};
            beach.kind=1;beach.u=0;beach.v=0;beach.w=3;beach.h=8;beach.n=1;
            beach.mask=(uint64_t(1)<<24)-1;
            beach.surface[0]=5.f;
            for(unsigned row=0;row<9;++row)for(unsigned col=0;col<9;++col){
                const float z=col<3?4.f:5.1f;
                beach.floor[row*17+col]=z;
                if(row<8&&col<8)beach.floor[row*17+9+col]=col<3?4.f:5.1f;
            }
            (*r)[32*64+32][0].terrain.push_back(beach);
            const auto data=Field::build(Field::keyAt("beach",camera,typename Tiles::Window{r},{}),{false,true,true,true,true});
            const auto &rgba=data.swash;
            assert(rgba.size()==4*size_t(GroundMap::kCells)*GroundMap::kCells);
            const auto lean=Field::build(Field::keyAt("beach",camera,typename Tiles::Window{r},{}),{false,true,true,false,true});
            assert(lean.swash==rgba && lean.rawLiquid.empty() && lean.shore.empty());
            // Existing sShore.rg preserved identically.
            for(size_t i=0;i<size_t(GroundMap::kCells)*GroundMap::kCells;++i){
                assert(rgba[4*i+0]==data.shore[2*i+0]);
                assert(rgba[4*i+1]==data.shore[2*i+1]);
            }
            // Submerged water cell: dist==0, sourceHeight==5.
            assert(cellAt(rgba,data.origin,-16.f,-6.f,4,2)==0.f);
            assert(std::fabs(cellAt(rgba,data.origin,-16.f,-6.f,4,3)-5.f)<1e-4f);
            // Dry beach 1.2 yd past waterline (wy=-13.7, zero liquid trust): valid dist <= 3 yd, sourceHeight==5.
            assert(cellAt(data.bed,data.origin,-16.f,-13.7f,4,3)==0.f);
            const float nearDist=cellAt(rgba,data.origin,-16.f,-13.7f,4,2);
            assert(nearDist>0.f && nearDist<=NorthlightTideglass::kShoreSwashMaxDistance);
            assert(std::fabs(cellAt(rgba,data.origin,-16.f,-13.7f,4,3)-5.f)<1e-4f);
            // Flat shelf of the same elevation 6 yd inland (wy=-18.5): beyond 3 yd cap -> invalid (< 0).
            assert(cellAt(rgba,data.origin,-16.f,-18.5f,4,2)<0.f);

            // Add a cliff barrier (z=6.0) at col==3 (wy in [-12.5..-16.7]) with low shelf z=5.1 behind it:
            // barrier and shelf behind it must stay invalid.
            auto rb=std::make_shared<typename Tiles::Region>();
            auto walled=beach;
            for(unsigned row=0;row<9;++row){
                walled.floor[row*17+3]=6.f;
                if(row<8)walled.floor[row*17+9+3]=6.f;
            }
            (*rb)[32*64+32][0].terrain.push_back(walled);
            const auto bData=Field::build(Field::keyAt("barrier",camera,typename Tiles::Window{rb},{}),{false,true,true,true,true});
            const auto &bRgba=bData.swash;
            assert(cellAt(bRgba,bData.origin,-16.f,-14.0f,4,2)<0.f);
            assert(cellAt(bRgba,bData.origin,-16.f,-17.5f,4,2)<0.f);
        }

        // 3. Lava and slime beside water: non-water, mixed boundary, and adjacent dry cells are invalid;
        //    distant ordinary water and its beach remain valid.
        for(const uint8_t hazard:{uint8_t(2),uint8_t(3)}){
            auto r=std::make_shared<typename Tiles::Region>();
            // Water in v=[0..4] (wx in [0..-16.7]), hazard in v=[4..8] (wx in [-16.7..-33.3]), u=[0..3] (wy in [0..-12.5]).
            auto waterCell=makeFlatCell(1,0,0,3,4,4.f,5.f);
            auto hazardCell=makeFlatCell(hazard,0,4,3,4,4.f,5.f);
            for(unsigned row=0;row<9;++row)for(unsigned col=3;col<9;++col){
                waterCell.floor[row*17+col]=5.1f;
                hazardCell.floor[row*17+col]=5.1f;
                if(row<8&&col<8){waterCell.floor[row*17+9+col]=5.1f;hazardCell.floor[row*17+9+col]=5.1f;}
            }
            (*r)[32*64+32][0].terrain.push_back(waterCell);
            (*r)[32*64+32][0].terrain.push_back(hazardCell);
            const auto data=Field::build(Field::keyAt("hazard",camera,typename Tiles::Window{r},{}),{false,true,true,true,true});
            const auto &rgba=data.swash;
            // Hazard cell and dry beach beside hazard are invalid.
            assert(cellAt(rgba,data.origin,-25.f,-6.f,4,2)<0.f);
            assert(cellAt(rgba,data.origin,-25.f,-13.5f,4,2)<0.f);
            // Ordinary water and beach well away from hazard remain valid.
            assert(cellAt(rgba,data.origin,-6.f,-6.f,4,2)==0.f);
            assert(cellAt(rgba,data.origin,-6.f,-13.5f,4,2)>0.f);
        }

        // 4. Overlapping water in both layer orders (including tie at key.z*16+8 == 8):
        //    no swash crosses the overlap strip.
        for(const bool swapOrder:{false,true}){
            auto r=std::make_shared<typename Tiles::Region>();
            // Ordinary water at u=[0..2] (wy in [0..-8.33]), overlapping water strip at u=[2..3] (wy in [-8.33..-12.5]),
            // dry beach at u=[3..8] (wy in [-12.5..-33.3]).
            auto base=makeFlatCell(1,0,0,3,8,4.f,5.f);
            for(unsigned row=0;row<9;++row)for(unsigned col=3;col<9;++col){
                base.floor[row*17+col]=5.1f;
                if(row<8&&col<8)base.floor[row*17+9+col]=5.1f;
            }
            auto overlap=makeFlatCell(1,2,0,1,8,4.f,11.f);
            for(unsigned row=0;row<9;++row)for(unsigned col=3;col<9;++col){
                overlap.floor[row*17+col]=5.1f;
                if(row<8&&col<8)overlap.floor[row*17+9+col]=5.1f;
            }
            (*r)[32*64+32][0].terrain.push_back(swapOrder?overlap:base);
            (*r)[32*64+32][0].terrain.push_back(swapOrder?base:overlap);
            const auto data=Field::build(Field::keyAt("overlap",camera,typename Tiles::Window{r},{}),{false,true,true,true,true});
            const auto &rgba=data.swash;
            // Overlap strip itself is invalid, and dry beach across it receives no swash.
            assert(cellAt(rgba,data.origin,-16.f,-10.f,4,2)<0.f);
            assert(cellAt(rgba,data.origin,-16.f,-13.5f,4,2)<0.f);
            // Clean ordinary water far from the overlap stays valid.
            assert(cellAt(rgba,data.origin,-16.f,-3.f,4,2)==0.f);
        }

        // 5. Sloping river: gentle stretch is valid on both sides; steep stretch is invalid on both sides.
        {
            auto r=std::make_shared<typename Tiles::Region>();
            typename Tiles::Cell river{};
            river.kind=1;river.u=0;river.v=0;river.w=3;river.h=8;river.n=(3+1)*(8+1);
            river.mask=(uint64_t(1)<<24)-1;
            // v=0..4 (wx in [0..-16.7]): gentle slope 0.02 yd/yd (0.083 yd per unit);
            // v=4..8 (wx in [-16.7..-33.3]): steep slope 0.30 yd/yd (1.25 yd per unit).
            float zRow[9];
            zRow[0]=10.f;
            for(int j=1;j<=4;++j) zRow[j]=zRow[j-1]-0.08f;
            for(int j=5;j<=8;++j) zRow[j]=zRow[j-1]-1.25f;
            for(int j=0;j<=8;++j)for(int i=0;i<=3;++i) river.surface[j*4+i]=zRow[j];
            for(unsigned row=0;row<9;++row)for(unsigned col=0;col<9;++col){
                const float wz=zRow[row];
                river.floor[row*17+col]=col<3?wz-1.f:wz+0.1f;
                if(row<8&&col<8){
                    const float mid=0.5f*(zRow[row]+zRow[row+1]);
                    river.floor[row*17+9+col]=col<3?mid-1.f:mid+0.1f;
                }
            }
            (*r)[32*64+32][0].terrain.push_back(river);
            const auto data=Field::build(Field::keyAt("river",camera,typename Tiles::Window{r},{}),{false,true,true,true,true});
            const auto &rgba=data.swash;
            // Gentle stretch (wx=-6): both wet side and dry bank are valid with matching sourceHeight.
            assert(cellAt(rgba,data.origin,-6.f,-6.f,4,2)==0.f);
            const float gentleDryDist=cellAt(rgba,data.origin,-6.f,-13.5f,4,2);
            assert(gentleDryDist>0.f && gentleDryDist<=NorthlightTideglass::kShoreSwashMaxDistance);
            const float gentleWetH=cellAt(rgba,data.origin,-6.f,-11.8f,4,3);
            const float gentleDryH=cellAt(rgba,data.origin,-6.f,-13.5f,4,3);
            assert(std::fabs(gentleWetH-gentleDryH)<0.08f);
            // Steep stretch (wx=-25): both wet side and dry bank are invalidated (< 0).
            assert(cellAt(rgba,data.origin,-25.f,-6.f,4,2)<0.f);
            assert(cellAt(rgba,data.origin,-25.f,-13.5f,4,2)<0.f);
        }

        // A diagonal step cannot pass through a pair of tall rocks or unknown cells.
        {
            constexpr size_t side=GroundMap::kCells,src=side+1,dst=src+side+1;
            typename Field::Data corner;
            corner.liquid=true;
            corner.bed.resize(4*side*side);
            corner.rawLiquid.assign(side*side,GroundMap::kUnknown);
            corner.rawLiquid[src]=5.f;
            corner.bed[4*src]=4.f;
            corner.bed[4*src+1]=1.f;
            corner.bed[4*dst]=5.05f;
            corner.bed[4*dst+1]=1.f;
            std::vector<float> rgba;
            NorthlightTideglass::fillShoreSwashField(corner,rgba);
            assert(rgba[4*src+2]==0 && rgba[4*dst+2]<0);
            for (const size_t j:{src+1,src+side}) {
                corner.bed[4*j]=5.6f;
                corner.bed[4*j+1]=1.f;
            }
            NorthlightTideglass::fillShoreSwashField(corner,rgba);
            assert(rgba[4*dst+2]<0);
            corner.bed[4*(src+1)]=5.05f;
            NorthlightTideglass::fillShoreSwashField(corner,rgba);
            assert(rgba[4*dst+2]>0 && rgba[4*dst+3]==5.f);
        }

        // All swash cells stay invalid inland.
        {
            std::vector<float> dryRgba;
            NorthlightTideglass::fillShoreSwashField(land,dryRgba);
            assert(cellAt(dryRgba,land.origin,0.f,0.f,4,2)<0.f);
        }
    }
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
