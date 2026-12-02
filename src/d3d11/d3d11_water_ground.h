#pragma once
#include "client/ground.h"
#include "d3d11_liquid_tiles.h"
#include "../gi/world_gi.h"

namespace nl11 {
struct WaterGround {
    using BVH=NorthlightGI::BVH;
    struct Data {std::vector<float> bed,shore;float origin[2]{};bool wet=false;};
    struct Key {std::string map;int x=0,y=0,z=0;LiquidTiles::Window tile;std::shared_ptr<const BVH> scene;
        bool operator==(const Key &k)const{return map==k.map && x==k.x && y==k.y && z==k.z && tile.cells==k.tile.cells && scene==k.scene;}
    };
    struct Lookup {const Key &key;LiquidTiles::Height last;bool terrainOnly=false;};
    inline static thread_local Lookup *lookup=nullptr;
    static Data build(Key key,bool coarse,bool terrainOnly=false) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        const float eye[]={float(key.x*12+6),float(key.y*12+6),float(key.z*16+8)};
        Lookup samples{key,{},terrainOnly};lookup=&samples;
        auto map=std::make_unique<GroundMap>(GroundMap::kCellSize*(coarse?4:1),false);
        map->Update(eye,[](float x,float y,float from,float to,float &z) {
            auto &q=*lookup;q.last=q.key.tile.sample(x,y,float(q.key.z*16+8));
            if (q.last.floorKnown) {z=q.last.floor;return true;}
            if (!q.key.scene) return false;
            if (q.last.wmo) from=std::min(from,q.last.surface+.05f);
            if (from<=to) return false;
            const auto &scene=*q.key.scene;
            float start=.001f;
            for (unsigned layer=0;layer<16 && start<from-to;++layer) {
                const auto hit=scene.tracePlane({x,y,from},{0,0,-1},start,from-to);
                if (!hit.hit) return false;
                if (!q.terrainOnly || scene.material(scene.scene().triangles[hit.triangle].material).terrain) {
                    z=hit.position.z;return true;
                }
                start=hit.distance+.002f;
            }
            return false;
        },[](float,float,float,float,float &z){z=lookup->last.surface;return lookup->last.kind!=0;},
           60,true,[](float,float,float,float,float&){return lookup->last.kind==2;});
        lookup=nullptr;
        Data result;
        const unsigned count=GroundMap::kCells*GroundMap::kCells;
        const auto *heights=map->Heights();
        const bool populated=terrainOnly
            ? std::any_of(heights,heights+count,[](float height){return height>GroundMap::kUnknown;})
            : map->NearbyWaterKnown();
        if (auto *packed=map->PackedTexture();packed && populated) {
            result.bed.assign(packed,packed+4*count);
            if (coarse) {
                const float *hot=map->LandDistances();
                for (unsigned i=0;i<count;++i) result.bed[4*i+3]=hot[i];
            } else if (!terrainOnly) {
                const float *shore=map->ShoreDistances(),*hot=map->LandDistances();
                result.shore.resize(2*count);
                for (unsigned i=0;i<count;++i) {result.shore[2*i]=shore[i];result.shore[2*i+1]=hot[i];}
            }
            std::copy_n(map->Origin(),2,result.origin);result.wet=true;
        }
        return result;
    }
    Key submitted,resident;
    std::future<Data> pending;
    Texture bed,shore;
    float origin[2]{};
    bool valid=false,requested=false;
    bool update(ID3D11Device *d,ID3D11DeviceContext *ctx,const std::string &map,const float *eye,
                const LiquidTiles::Window &window,const std::shared_ptr<const BVH> &scene,float (&rows)[256][4],bool coarse=false,
                bool terrainOnly=false) {
        Key wanted{map,int(std::floor(eye[0]/12)),int(std::floor(eye[1]/12)),int(std::floor(eye[2]/16)),window,scene};
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            Data data;
            try {data=pending.get();} catch(const std::exception &) {}
            if (wanted.map==submitted.map && wanted.tile.cells==submitted.tile.cells) {
                const auto n=GroundMap::kCells;
                if (data.wet && !bed.srv) bed.create(d,n,n,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false);
                if (data.wet && !coarse && !terrainOnly && !shore.srv) shore.create(d,n,n,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,{1,0},false);
                valid=data.wet && bed.srv && (coarse || terrainOnly || shore.srv);resident=submitted;
                if (valid) {
                    std::copy_n(data.origin,2,origin);
                    ctx->UpdateSubresource(bed.texture.Get(),0,nullptr,data.bed.data(),n*16,0);
                    if (!coarse && !terrainOnly) ctx->UpdateSubresource(shore.texture.Get(),0,nullptr,data.shore.data(),n*8,0);
                }
            }
        }
        if ((window.cells || (terrainOnly && scene)) && !pending.valid() && (!requested || !(submitted==wanted))) {
            submitted=wanted;
            try {pending=std::async(std::launch::async,build,submitted,coarse,terrainOnly);requested=true;} catch(const std::system_error &) {requested=false;}
        }
        if (!valid || resident.map!=map || resident.tile.cells!=window.cells ||
            std::abs(wanted.x-resident.x)>3 || std::abs(wanted.y-resident.y)>3) return false;
        if (coarse) {
            rows[90][0]=origin[0];rows[90][1]=origin[1];rows[90][2]=.25f/GroundMap::kArea;return true;
        }
        rows[26][0]=origin[0];rows[26][1]=origin[1];rows[26][2]=1.f/GroundMap::kArea;
        rows[27][0]=1.f/(4*GroundMap::kCells);rows[27][1]=GroundMap::kCellSize/4;rows[31][2]=1;
        return true;
    }
};
}
