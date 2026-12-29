#pragma once
#include "client/ground.h"
#include "../gi/world_gi.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <memory>
#include <queue>
#include <string>
#include <system_error>
#include <vector>

namespace NorthlightTideglass {
struct GroundFieldOptions {
    bool coarse=false;       // cells four times as wide, for distant lava banks
    bool terrainOnly=false;  // skip models that stand on the terrain
    bool shore=true;         // distances to the shore and to land
    bool copyLiquid=false;   // retain the raw heights for the cooperative core
};

// The heights Tideglass samples as sSeabed and sShore, built on a worker thread around the camera.
template<class Tiles> struct GroundField {
    using BVH=NorthlightGI::BVH;
    using Window=typename Tiles::Window;
    // bed holds ground height, ground known, liquid height, liquid known.
    // ground and liquid: some height of that kind is known. slime: the terrain itself holds slime.
    struct Data {
        std::vector<float> bed,shore,rawLiquid;
        // Empty for ordinary water. Never derive the liquid kind from smoothed shore distances.
        std::vector<uint8_t> nonWater;
        // Empty when no conflicting liquid layers overlap at the same XY.
        std::vector<uint8_t> liquidConflict;
        float nearby=0,range=0;
        float origin[2]{};
        bool ground=false,liquid=false,slime=false;
    };
    struct Key {
        std::string map;int x=0,y=0,z=0;Window tile;std::shared_ptr<const BVH> scene;
        bool operator==(const Key &k) const {
            return map==k.map && x==k.x && y==k.y && z==k.z && tile.cells==k.tile.cells && scene==k.scene;
        }
    };

    static Key keyAt(const std::string &map,const float *eye,const Window &window,const std::shared_ptr<const BVH> &scene) {
        return {map,int(std::floor(eye[0]/12)),int(std::floor(eye[1]/12)),int(std::floor(eye[2]/16)),window,scene};
    }

    static Data build(const Key &key,GroundFieldOptions options) {
        const float eye[]={float(key.x*12+6),float(key.y*12+6),float(key.z*16+8)};
        auto map=std::make_unique<GroundMap>(GroundMap::kCellSize*(options.coarse?4:1),false);
        Data result;
        const bool classify=!options.coarse && (!options.terrainOnly || options.copyLiquid);
        Lookup samples{key,{},options.terrainOnly,false,map->Origin(),
                       classify?&result.nonWater:nullptr,classify?&result.liquidConflict:nullptr};
        lookup=&samples;
        map->Update(eye,groundAt,[](float,float,float,float,float &z) {
               const auto &last=lookup->last;
               lookup->slime|=last.kind==3 && !last.wmo;
               z=last.surface;return last.kind!=0;
           },
           60,true,[](float,float,float,float,float&){return lookup->last.kind==2;});
        lookup=nullptr;
        const unsigned count=GroundMap::kCells*GroundMap::kCells;
        const auto *heights=map->Heights();
        const auto *packed=map->PackedTexture();
        if (!packed) return result;
        result.ground=std::any_of(heights,heights+count,[](float height){return height>GroundMap::kUnknown;});
        result.liquid=map->NearbyWaterKnown();result.slime=samples.slime;
        if (!result.ground && !result.liquid) return result;
        result.bed.assign(packed,packed+4*count);
        if (options.copyLiquid && result.liquid) {
            result.rawLiquid.assign(map->LiquidHeights(),map->LiquidHeights()+count);
            result.nearby=map->NearbyWater();result.range=map->WaterHeightRange();
        }
        const float *shore=map->ShoreDistances(),*land=map->LandDistances();
        if (options.coarse) {
            for (unsigned i=0;i<count;++i) result.bed[4*i+3]=land[i];
        } else if (options.shore) {
            result.shore.resize(2*count);
            for (unsigned i=0;i<count;++i) {result.shore[2*i]=shore[i];result.shore[2*i+1]=land[i];}
        }
        std::copy_n(map->Origin(),2,result.origin);
        return result;
    }

    // Hands a finished build to publish(data), which returns whether it could be used, and starts the next one.
    template<class Publish>
    void update(const Key &wanted,GroundFieldOptions options,void (*workerStarted)(),Publish publish) {
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            Data data;
            try {data=pending.get();} catch(const std::exception &) {}
            if (requested && wanted.map==submitted.map && wanted.tile.cells==submitted.tile.cells) {
                valid=publish(data);resident=submitted;
            }
        }
        if ((wanted.tile.cells || (options.terrainOnly && wanted.scene)) && !pending.valid() &&
            (!requested || !(submitted==wanted))) {
            submitted=wanted;
            try {
                pending=std::async(std::launch::async,[key=submitted,options,workerStarted] {
                    if (workerStarted) workerStarted();
                    return build(key,options);
                });
                requested=true;
            } catch(const std::system_error &) {requested=false;}
        }
    }

    // Stop retaining a retired scene without waiting for a worker on the device thread.
    void invalidate() {
        valid=requested=false;
        submitted={};resident={};
    }

    // Whether the published heights still reach far enough around this camera.
    bool reaches(const Key &wanted) const {
        return valid && resident.map==wanted.map && std::abs(wanted.x-resident.x)<=3 && std::abs(wanted.y-resident.y)<=3;
    }
    // The same, and from the liquids that are loaded now.
    bool covers(const Key &wanted) const {return reaches(wanted) && resident.tile.cells==wanted.tile.cells;}
    bool settled(const Key &wanted) const {return !pending.valid() && requested && submitted==wanted;}

private:
    struct Lookup {
        const Key &key;
        typename Tiles::Height last;
        bool terrainOnly,slime;
        const float* origin;
        std::vector<uint8_t>* nonWater;
        std::vector<uint8_t>* liquidConflict;
    };
    inline static thread_local Lookup *lookup=nullptr;

    static bool groundAt(float x,float y,float from,float to,float &z) {
        auto &q=*lookup;
        bool conflicted=false;
        q.last=q.liquidConflict?q.key.tile.sample(x,y,float(q.key.z*16+8),false,&conflicted)
                               :q.key.tile.sample(x,y,float(q.key.z*16+8));
        if ((q.nonWater && q.last.kind>1) || (q.liquidConflict && conflicted)) {
            // Update queries cell centres in rings around the camera, not in row order.
            constexpr unsigned side=GroundMap::kCells;
            const unsigned col=unsigned((x-q.origin[0])/GroundMap::kCellSize);
            const unsigned row=unsigned((y-q.origin[1])/GroundMap::kCellSize);
            if (col<side && row<side) {
                if (q.nonWater && q.last.kind>1) {
                    if (q.nonWater->empty()) q.nonWater->resize(side*side);
                    (*q.nonWater)[row*side+col]=1;
                }
                if (q.liquidConflict && conflicted) {
                    if (q.liquidConflict->empty()) q.liquidConflict->resize(side*side);
                    (*q.liquidConflict)[row*side+col]=1;
                }
            }
        }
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
    }

    Key submitted,resident;
    std::future<Data> pending;
    bool valid=false,requested=false;
};

// Water constants that place the ground map. Its cells are four ripple cells wide.
inline void groundFieldRows(float (*c)[4],const float *origin,bool liquid=true) {
    c[26][0]=origin[0];c[26][1]=origin[1];c[26][2]=1.f/GroundMap::kArea;
    c[27][0]=1.f/(4*GroundMap::kCells);c[27][1]=GroundMap::kCellSize/4;
    c[31][2]=liquid?1.f:0.f;
}

inline constexpr float kShoreSwashMaxDistance=3.0f;
inline constexpr float kShoreSwashBarrierHeight=0.40f;
inline constexpr float kShoreSwashMaxSourceSlope=0.08f;
inline constexpr float kShoreSwashMaxSourceMismatch=0.08f;

// Populate the fine Vulkan sShore RGBA texture: preserve .rg (shore, land) and write bounded
// dry-side distance (.b, < 0 when invalid) and source water height (.a) from known submerged ordinary water.
template<class Data>
inline void fillShoreSwashField(const Data &data,std::vector<float> &rgbaShore) {
    constexpr int side=GroundMap::kCells;
    constexpr size_t count=size_t(side)*side;
    constexpr float cell=GroundMap::kCellSize;
    constexpr float diag=cell*1.41421356237f;
    rgbaShore.resize(4*count);
    for (size_t i=0;i<count;++i) {
        rgbaShore[4*i+0]=2*i<data.shore.size()?data.shore[2*i]:0.f;
        rgbaShore[4*i+1]=2*i+1<data.shore.size()?data.shore[2*i+1]:0.f;
        rgbaShore[4*i+2]=-1.f;
        rgbaShore[4*i+3]=0.f;
    }
    if (!data.liquid || data.rawLiquid.size()!=count || data.bed.size()!=4*count) return;

    const auto groundKnown=[&](size_t i){return data.bed[4*i+1]>0.5f;};
    const auto groundZ=[&](size_t i){return data.bed[4*i+0];};
    const auto liquidKnown=[&](size_t i){return data.rawLiquid[i]>GroundMap::kUnknown;};
    const auto liquidZ=[&](size_t i){return data.rawLiquid[i];};
    const auto isNonWater=[&](size_t i){return !data.nonWater.empty() && data.nonWater[i]!=0;};
    const auto isConflict=[&](size_t i){return !data.liquidConflict.empty() && data.liquidConflict[i]!=0;};
    const auto submerged=[&](size_t i){return groundKnown(i) && liquidKnown(i) && groundZ(i)<liquidZ(i);};

    std::vector<uint8_t> badWater(count,0),blocked(count,0);
    for (int y=0;y<side;++y) {
        for (int x=0;x<side;++x) {
            const size_t i=size_t(y)*side+x;
            if (isNonWater(i) || isConflict(i)) {badWater[i]=1;continue;}
            if (!submerged(i)) continue;
            const float h=liquidZ(i);
            bool bad=false;
            for (int dy=-1;dy<=1 && !bad;++dy) {
                const int ny=y+dy;
                if (ny<0 || ny>=side) continue;
                for (int dx=-1;dx<=1;++dx) {
                    if (!dx && !dy) continue;
                    const int nx=x+dx;
                    if (nx<0 || nx>=side) continue;
                    const size_t n=size_t(ny)*side+nx;
                    if (isNonWater(n) || isConflict(n)) {bad=true;break;}
                    if (liquidKnown(n)) {
                        const float step=(dx && dy)?diag:cell;
                        if (std::abs(h-liquidZ(n))>kShoreSwashMaxSourceSlope*step) {bad=true;break;}
                    }
                }
            }
            if (bad) badWater[i]=1;
        }
    }

    for (int y=0;y<side;++y) {
        for (int x=0;x<side;++x) {
            const size_t i=size_t(y)*side+x;
            if (!groundKnown(i) || badWater[i]) {blocked[i]=1;continue;}
            if (submerged(i)) continue;
            for (int dy=-1;dy<=1 && !blocked[i];++dy) {
                const int ny=y+dy;
                if (ny<0 || ny>=side) continue;
                for (int dx=-1;dx<=1;++dx) {
                    if (!dx && !dy) continue;
                    const int nx=x+dx;
                    if (nx<0 || nx>=side) continue;
                    if (badWater[size_t(ny)*side+nx]) {blocked[i]=1;break;}
                }
            }
        }
    }

    constexpr float kInf=std::numeric_limits<float>::infinity();
    std::vector<float> dist(count,kInf),srcHeight(count,0.f);
    struct Node {
        float d;
        uint32_t idx;
        bool operator>(const Node &o) const {return d>o.d;}
    };
    std::priority_queue<Node,std::vector<Node>,std::greater<Node>> pq;

    for (int y=0;y<side;++y) {
        for (int x=0;x<side;++x) {
            const size_t i=size_t(y)*side+x;
            if (blocked[i] || !submerged(i)) continue;
            dist[i]=0.f;
            srcHeight[i]=liquidZ(i);
            bool border=false;
            for (int dy=-1;dy<=1 && !border;++dy) {
                const int ny=y+dy;
                if (ny<0 || ny>=side) continue;
                for (int dx=-1;dx<=1;++dx) {
                    if (!dx && !dy) continue;
                    const int nx=x+dx;
                    if (nx<0 || nx>=side) continue;
                    const size_t n=size_t(ny)*side+nx;
                    if (!blocked[n] && !submerged(n)) {border=true;break;}
                }
            }
            if (border) pq.push({0.f,uint32_t(i)});
        }
    }

    while (!pq.empty()) {
        const Node cur=pq.top();pq.pop();
        if (cur.d>dist[cur.idx]+1e-6f) continue;
        const int x=int(cur.idx%side),y=int(cur.idx/side);
        const float h=srcHeight[cur.idx];
        for (int dy=-1;dy<=1;++dy) {
            const int ny=y+dy;
            if (ny<0 || ny>=side) continue;
            for (int dx=-1;dx<=1;++dx) {
                if (!dx && !dy) continue;
                const int nx=x+dx;
                if (nx<0 || nx>=side) continue;
                const size_t n=size_t(ny)*side+nx;
                if (blocked[n] || submerged(n)) continue;
                if (groundZ(n)-h>kShoreSwashBarrierHeight) continue;
                if (liquidKnown(n) && std::abs(liquidZ(n)-h)>kShoreSwashMaxSourceMismatch) continue;
                const float nd=cur.d+((dx && dy)?diag:cell);
                if (nd>kShoreSwashMaxDistance+1e-4f) continue;
                if (nd<dist[n]) {
                    dist[n]=nd;
                    srcHeight[n]=h;
                    pq.push({nd,uint32_t(n)});
                }
            }
        }
    }

    std::vector<uint8_t> mismatch(count,0);
    for (int y=0;y<side;++y) {
        for (int x=0;x<side;++x) {
            const size_t i=size_t(y)*side+x;
            if (!(dist[i]<=kShoreSwashMaxDistance+1e-4f)) continue;
            if (x+1<side) {
                const size_t n=i+1;
                if (dist[n]<=kShoreSwashMaxDistance+1e-4f &&
                    std::abs(srcHeight[i]-srcHeight[n])>kShoreSwashMaxSourceMismatch) {
                    mismatch[i]=mismatch[n]=1;
                }
            }
            if (y+1<side) {
                const size_t n=i+side;
                if (dist[n]<=kShoreSwashMaxDistance+1e-4f &&
                    std::abs(srcHeight[i]-srcHeight[n])>kShoreSwashMaxSourceMismatch) {
                    mismatch[i]=mismatch[n]=1;
                }
            }
        }
    }

    for (size_t i=0;i<count;++i) {
        if (dist[i]<=kShoreSwashMaxDistance+1e-4f && !mismatch[i]) {
            rgbaShore[4*i+2]=std::min(dist[i],kShoreSwashMaxDistance);
            rgbaShore[4*i+3]=srcHeight[i];
        }
    }
}
}
