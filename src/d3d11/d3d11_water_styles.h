#pragma once
#include "client/native_liquid.h"
#include "d3d11_liquid_tiles.h"
#include "d3d11_water_program.h"
#include <limits>
#include <tuple>

namespace nl11 {
struct WaterStyles {
    struct Light {float centre[3],inner,outer,colour[2][3];};
    std::map<std::string,std::vector<Light>> maps;
    NativeLiquidFrame frame;
    Texture regions;
    std::shared_ptr<const LiquidTiles::Region> resident;
    int startX=0,startY=0;
    static constexpr int side=3*128;
    static constexpr float worldZero=1600.f/3*32,cellScale=6.f/25;

    bool open(const std::filesystem::path &path) {
        std::ifstream in(path,std::ios::binary);
        auto read=[&](auto &v) {return bool(in.read(reinterpret_cast<char*>(&v),sizeof v));};
        char magic[8]; uint32_t count;
        if (!read(magic) || std::memcmp(magic,"NLSTYLE1",8) || !read(count) || count>1024) return false;
        decltype(maps) all;
        for (uint32_t i=0;i<count;++i) {
            uint8_t size; uint16_t lights;
            if (!read(size) || !size || size>63 || !read(lights) || !lights || lights>2048) return false;
            std::string name(size,' ');
            if (!in.read(name.data(),size)) return false;
            std::vector<Light> rows(lights);
            for (auto &row:rows) {
                if (!read(row) || !std::isfinite(row.inner) || !std::isfinite(row.outer)) return false;
                for (float v:row.centre) if (!std::isfinite(v)) return false;
                for (const auto &rgb:row.colour)
                    for (float v:rgb) if (!std::isfinite(v) || (v!=-1.f && (v<0 || v>1))) return false;
            }
            for (const auto &rgb:rows.front().colour)
                if (std::min({rgb[0],rgb[1],rgb[2]})<0) return false;
            if (!all.emplace(std::move(name),std::move(rows)).second) return false;
        }
        if (in.peek()!=std::char_traits<char>::eof()) return false;
        maps=std::move(all);return true;
    }

    void select(std::string map,const float *eye) {
        frame.baseKnown=false;frame.lights.clear();
        for (char &ch:map) if (ch>='A' && ch<='Z') ch+=32;
        const auto found=maps.find(map);
        if (found==maps.end()) return;
        const auto &lights=found->second;
        for (unsigned kind=0;kind<2;++kind) std::copy_n(lights.front().colour[kind],3,frame.base[kind]);
        struct Candidate {size_t index;float distance,outside;};
        std::vector<Candidate> nearby;
        for (size_t i=1;i<lights.size();++i) {
            const auto &l=lights[i];
            const float distance=std::hypot(eye[0]-l.centre[0],eye[1]-l.centre[1],eye[2]-l.centre[2]);
            if (l.inner>=0 && l.outer>l.inner && distance-l.outer<2000) nearby.push_back({i,distance,distance-l.outer});
        }
        const size_t count=std::min<size_t>(nearby.size(),NativeLiquidFrame::MaxStyleLights);
        std::partial_sort(nearby.begin(),nearby.begin()+count,nearby.end(),[](auto a,auto b) {
            return std::tie(a.outside,a.index)<std::tie(b.outside,b.index);
        });
        nearby.resize(count);
        std::stable_sort(nearby.begin(),nearby.end(),[](auto a,auto b) {return a.distance>b.distance;});
        for (auto candidate:nearby) {
            const auto &l=lights[candidate.index];
            auto &out=frame.lights.emplace_back();
            std::copy_n(l.centre,3,out.centre);out.inner=l.inner;out.outer=l.outer;
            for (unsigned kind=0;kind<2;++kind) {
                out.usable[kind]=l.colour[kind][0]>=0;
                std::copy_n(l.colour[kind],3,out.colour[kind]);
            }
        }
        frame.baseKnown=true;
    }

    bool possible(const float *eye) const {
        if (!frame.baseKnown) return false;
        const float reach=2000.f;
        const float bounds[]={eye[0]-reach,eye[1]-reach,eye[2]-reach,eye[0]+reach,eye[1]+reach,eye[2]+reach};
        return frame.StyleAt(bounds,0)!=LiquidKind::Water || frame.StyleAt(bounds,1)!=LiquidKind::Water;
    }

    bool bind(ID3D11Device *d,ID3D11DeviceContext *ctx,const LiquidTiles::Window &window,float (&rows)[256][4]) {
        if (!window.cells || window.cells->empty()) return false;
        if (resident!=window.cells) {
            int west=64,north=64;
            for (const auto &tile:*window.cells) {west=std::min(west,tile.first%64);north=std::min(north,tile.first/64);}
            const float inf=std::numeric_limits<float>::infinity();
            std::vector<std::array<float,4>> ranges(side*side,{inf,-inf,inf,-inf});
            bool found=false;
            for (const auto &[id,tile]:*window.cells) {
                const int tx=(id%64-west)*128,ty=(id/64-north)*128;
                if (tx>=side || ty>=side) continue;
                for (const auto &chunk:tile) for (const auto &c:chunk.terrain) {
                    if (c.kind!=LiquidTiles::Ocean && c.kind!=LiquidTiles::River) continue;
                    const unsigned kind=c.kind==LiquidTiles::River?2:0;
                    for (int j=0;j<c.h;++j) for (int i=0;i<c.w;++i) {
                        if (!(c.mask & (uint64_t(1)<<(j*c.w+i)))) continue;
                        const int x=tx+c.x*8+c.u+i,y=ty+c.y*8+c.v+j;
                        const auto *h=c.surface+(c.n==1?0:j*(c.w+1)+i);
                        const float z0=h[0],z1=c.n==1?z0:h[1],z2=c.n==1?z0:h[c.w+1],z3=c.n==1?z0:h[c.w+2];
                        auto &range=ranges[y*side+x];
                        range[kind]=std::min({range[kind],z0,z1,z2,z3});
                        range[kind+1]=std::max({range[kind+1],z0,z1,z2,z3});
                        found=true;
                    }
                }
            }
            if (!found || (!regions.srv && !regions.create(d,side,side,DXGI_FORMAT_R32G32B32A32_FLOAT,
                DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false))) return false;
            ctx->UpdateSubresource(regions.texture.Get(),0,nullptr,ranges.data(),side*16,0);
            startX=west*128;startY=north*128;resident=window.cells;
        }
        rows[96][3]=float(frame.lights.size());
        for (unsigned kind=0;kind<2;++kind) for (unsigned ch=0;ch<3;++ch)
            rows[96+kind][ch]=float(frame.base[kind][ch]);
        for (size_t i=0;i<frame.lights.size();++i) {
            const auto &l=frame.lights[i];
            for (unsigned ch=0;ch<3;++ch) rows[98+i][ch]=float(l.centre[ch]);
            rows[98+i][3]=float(l.outer);
            for (unsigned kind=0;kind<2;++kind) {
                auto &row=rows[114+16*kind+i];
                for (unsigned ch=0;ch<3;++ch) row[ch]=float(l.colour[kind][ch]);
                row[3]=l.usable[kind]?float(1/(l.outer-l.inner)):0;
            }
        }
        rows[146][0]=worldZero; rows[146][1]=cellScale;rows[146][2]=float(startX);rows[146][3]=float(startY);
        return true;
    }
};
}
