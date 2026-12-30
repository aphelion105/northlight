#pragma once
#include "client/ground.h"
#include "tideglass_shore_limits.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <vector>

namespace NorthlightTideglass {
// Preserve .rg (shore, land) in the fine sShore texture and write bounded
// dry-side distance (.b, < 0 when invalid) and source water height (.a) from known submerged ordinary water.
template<class Data>
inline void fillShoreSwashField(const Data &data,std::vector<float> &rgbaShore,float *minDepth=nullptr) {
    constexpr int side=GroundMap::kCells;
    constexpr size_t count=size_t(side)*side;
    constexpr float cell=GroundMap::kCellSize;
    constexpr float diag=cell*1.41421356237f;
    float shallowest=1.e30f;
    if (minDepth) *minDepth=shallowest;
    rgbaShore.resize(4*count);
    for (size_t i=0;i<count;++i) {
        rgbaShore[4*i+0]=2*i<data.shore.size()?data.shore[2*i]:0.f;
        rgbaShore[4*i+1]=2*i+1<data.shore.size()?data.shore[2*i+1]:0.f;
        rgbaShore[4*i+2]=-1.f;
        rgbaShore[4*i+3]=0.f;
    }
    if (!data.liquid || data.rawLiquid.size()!=count || data.bed.size()!=4*count ||
        (!data.nonWater.empty() && data.nonWater.size()!=count) ||
        (!data.liquidConflict.empty() && data.liquidConflict.size()!=count)) return;

    const auto groundKnown=[&](size_t i){return data.bed[4*i+1]>0.5f && std::isfinite(data.bed[4*i]);};
    const auto groundZ=[&](size_t i){return data.bed[4*i+0];};
    const auto liquidKnown=[&](size_t i){return data.rawLiquid[i]>GroundMap::kUnknown && std::isfinite(data.rawLiquid[i]);};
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

    const auto passable=[&](size_t i,float h) {
        return !blocked[i] && groundZ(i)-h<=kShoreSwashBarrierHeight &&
               (!liquidKnown(i) || std::abs(liquidZ(i)-h)<=kShoreSwashMaxSourceMismatch);
    };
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
                if (submerged(n) || !passable(n,h)) continue;
                // Two barriers touching at a corner must also stop diagonal propagation.
                if (dx && dy && !passable(size_t(y)*side+nx,h) && !passable(size_t(ny)*side+x,h)) continue;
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
            shallowest=std::min(shallowest,srcHeight[i]-groundZ(i));
        }
    }
    if (minDepth) *minDepth=shallowest;
}
}
