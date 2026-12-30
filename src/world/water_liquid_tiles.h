#pragma once
#include "../miniz/miniz_tinfl.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <vector>
#include <cstring>

namespace NorthlightLiquidArchive {
class LiquidTiles {
public:
    enum : uint8_t { Ocean=4, River=5 };
    struct Cell {
        uint8_t x,y,kind,u,v,w,h,n;
        uint64_t mask;
        uint32_t holes;
        float origin[3],floor[145],surface[81];
    };
    struct WmoCell {
        uint8_t kind;
        float bottom;
        float corners[4][3];

        // Invert the projected bilinear grid to retain native interpolation on sloped cells.
        bool surface(float x,float y,float &z) const {
            double a[3],b[3],c[3];
            for (int i=0;i<3;++i) {
                a[i]=double(corners[1][i])-corners[0][i];
                b[i]=double(corners[2][i])-corners[0][i];
                c[i]=double(corners[3][i])-corners[0][i]-a[i]-b[i];
            }
            const double dx=double(x)-corners[0][0],dy=double(y)-corners[0][1];
            double u=0,v=0;
            for (int i=0;i<4;++i) {
                const double rx=dx-a[0]*u-b[0]*v-c[0]*u*v,ry=dy-a[1]*u-b[1]*v-c[1]*u*v;
                if (std::abs(rx)+std::abs(ry)<1e-5) break;
                const double ux=a[0]+c[0]*v,uy=a[1]+c[1]*v,vx=b[0]+c[0]*u,vy=b[1]+c[1]*u;
                const double det=ux*vy-uy*vx;
                if (std::abs(det)<1e-6) return false;
                u+=(rx*vy-ry*vx)/det;
                v+=(ux*ry-uy*rx)/det;
            }
            if (!(u>=-1e-5 && v>=-1e-5 && u<=1+1e-5 && v<=1+1e-5) ||
                std::abs(dx-a[0]*u-b[0]*v-c[0]*u*v)+std::abs(dy-a[1]*u-b[1]*v-c[1]*u*v)>1e-4) return false;
            z=float(corners[0][2]+a[2]*u+b[2]*v+c[2]*u*v);
            return std::isfinite(z);
        }
    };
    struct Chunk {std::vector<Cell> terrain;std::vector<WmoCell> indoors;};
    using Tile = std::array<Chunk,256>;
    using Region = std::map<int,Tile>;
private:
    struct Entry { uint64_t offset; uint32_t packed, raw; };
    using Key = std::pair<std::string,int>;
    std::filesystem::path file;
    std::map<Key,Entry> entries;
    Key current,loading;
    std::shared_ptr<const Region> tile;
    std::future<Region> pending;
    bool hasWmo=false;
    static constexpr double unit=25./6.,chunk=8*unit,zero=chunk*512;
    static int grid(double coord) {return int(std::floor((zero-coord)/chunk));}
    template<class T> static bool get(std::istream &in,T &v) {
        return bool(in.read(reinterpret_cast<char*>(&v),sizeof v));
    }
    static Tile load(std::filesystem::path path, int id, Entry e, bool hasWmo) {
        Tile result;
        std::ifstream in(path,std::ios::binary);
        std::vector<uint8_t> packed(e.packed),raw(e.raw);
        if (!in.seekg(e.offset).read(reinterpret_cast<char*>(packed.data()),e.packed) ||
            tinfl_decompress_mem_to_mem(raw.data(),raw.size(),packed.data(),packed.size(),
                                       TINFL_FLAG_PARSE_ZLIB_HEADER)!=raw.size()) return {};
        size_t pos=0;
        while (pos<raw.size()) {
            if (hasWmo && raw[pos]==255) {
                constexpr size_t recordSize=54;
                if (raw.size()-pos<recordSize) return {};
                WmoCell c{};
                c.kind=raw[pos+1];
                std::memcpy(&c.bottom,raw.data()+pos+2,4);
                std::memcpy(c.corners,raw.data()+pos+6,48);
                pos+=recordSize;
                if (c.kind<1 || c.kind>3 || !std::isfinite(c.bottom)) return {};
                int minX=1024,minY=1024,maxX=-1,maxY=-1;
                for (const auto &p:c.corners) {
                    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) ||
                        std::abs(p[0])>18000 || std::abs(p[1])>18000) return {};
                    minX=std::min(minX,grid(p[1]));maxX=std::max(maxX,grid(p[1]));
                    minY=std::min(minY,grid(p[0]));maxY=std::max(maxY,grid(p[0]));
                }
                const int startX=(id%64)*16,startY=(id/64)*16;
                for (int y=std::max(minY,startY);y<=std::min(maxY,startY+15);++y)
                    for (int x=std::max(minX,startX);x<=std::min(maxX,startX+15);++x)
                        result[(y-startY)*16+x-startX].indoors.push_back(c);
                continue;
            }
            Cell c{};
            if (raw.size()-pos<612) return {};
            std::memcpy(&c.x,raw.data()+pos,8);
            if (c.x>=16 || c.y>=16 || c.kind<1 || c.kind>(hasWmo?unsigned(River):3u) || !c.w || !c.h ||
                c.u+c.w>8 || c.v+c.h>8 || (c.n!=1 && c.n!=(c.w+1)*(c.h+1))) return {};
            std::memcpy(&c.mask,raw.data()+pos+8,8);
            std::memcpy(&c.holes,raw.data()+pos+16,4);
            std::memcpy(c.origin,raw.data()+pos+20,12);
            std::memcpy(c.floor,raw.data()+pos+32,580);
            pos+=612;
            if (raw.size()-pos<c.n*4u) return {};
            std::memcpy(c.surface,raw.data()+pos,c.n*4u);
            pos+=c.n*4u;
            result[c.y*16+c.x].terrain.push_back(c);
        }
        return result;
    }
public:
    struct Height {bool floorKnown=false;unsigned kind=0;float floor=0,surface=0;bool wmo=false;unsigned style=0;};
    struct Window {
        std::shared_ptr<const Region> cells;
        Height sample(float wx,float wy,float wz,bool underwater=false,bool *conflict=nullptr) const {
            Height result{};
            if (conflict) *conflict=false;
            if (!cells || !std::isfinite(wx) || !std::isfinite(wy) || !std::isfinite(wz) ||
                std::abs(wx)>18000 || std::abs(wy)>18000) return result;
            const int gx=grid(wy),gy=grid(wx);
            if (gx<0 || gx>=1024 || gy<0 || gy>=1024) return result;
            const auto found=cells->find((gy/16)*64+gx/16);
            if (found==cells->end()) return result;
            const Chunk &area=found->second[(gy%16)*16+gx%16];
            bool seen=false,firstWmo=false;
            unsigned firstKind=0;
            float firstSurface=0;
            for (const Cell &c:area.terrain) {
                float u=float((c.origin[1]-wy)/unit),v=float((c.origin[0]-wx)/unit);
                if (!(u>=0 && u<8 && v>=0 && v<8)) continue;
                int x=int(u),y=int(v),i=x-c.u,j=y-c.v;
                if (c.holes & (1u<<((y/2)*4+x/2))) continue;
                float dx=u-x-.5f,dy=v-y-.5f;
                const float *f=c.floor+17*y+x;
                float ground=c.origin[2]+f[9]*(1-2*std::max(std::abs(dx),std::abs(dy)));
                if (std::abs(dx)>std::abs(dy)) {
                    const int edge=dx>0?1:0;
                    ground+=f[edge]*(std::abs(dx)-dy)+f[edge+17]*(std::abs(dx)+dy);
                } else {
                    const int edge=dy>0?17:0;
                    ground+=f[edge]*(std::abs(dy)-dx)+f[edge+1]*(std::abs(dy)+dx);
                }
                result.floorKnown=true;result.floor=ground;
                if (i<0 || j<0 || i>=c.w || j>=c.h || !(c.mask & (uint64_t(1)<<(j*c.w+i)))) continue;
                float height=c.surface[0];
                if (c.n!=1) {
                    const float *s=c.surface+j*(c.w+1)+i;
                    const float fu=u-x,fv=v-y;
                    height=(1-fv)*(s[0]*(1-fu)+s[1]*fu)+fv*(s[c.w+1]*(1-fu)+s[c.w+2]*fu);
                }
                if (underwater && (wz<=ground-.05f || height-wz<=.01f)) continue;
                const unsigned kind=c.kind>=Ocean?1:c.kind;
                if (conflict) {
                    if (seen && (kind!=firstKind || firstWmo || std::abs(height-firstSurface)>1e-3f)) *conflict=true;
                    if (!seen) {seen=true;firstKind=kind;firstWmo=false;firstSurface=height;}
                }
                if (!result.kind || std::abs(height-wz)<std::abs(result.surface-wz)) {
                    result.kind=kind;
                    result.style=c.kind>=Ocean?c.kind-Ocean+1:0;
                    result.surface=height;
                }
            }
            for (const WmoCell &c:area.indoors) {
                float height;
                if (!c.surface(wx,wy,height) || (underwater && (wz<c.bottom-.05f || height-wz<=.01f))) continue;
                if (conflict) {
                    if (seen && (c.kind!=firstKind || !firstWmo || std::abs(height-firstSurface)>1e-3f)) *conflict=true;
                    if (!seen) {seen=true;firstKind=c.kind;firstWmo=true;firstSurface=height;}
                }
                if (!result.kind || std::abs(height-wz)<=std::abs(result.surface-wz)) {
                    result={false,c.kind,0,height,true};
                }
            }
            return result;
        }
    };
    Window window;
    bool open(const std::filesystem::path &path) {
        std::ifstream in(path,std::ios::binary|std::ios::ate);
        const auto size=in.tellg();
        in.seekg(0);
        char magic[8]; uint64_t directory; uint32_t count;
        if (!get(in,magic)) return false;
        const bool withWmo=!std::memcmp(magic,"NLLIQ12",8);
        if ((!withWmo && std::memcmp(magic,"NLLIQ11",8)) || !get(in,directory) || !get(in,count) ||
            !count || count>100000 || directory<20 || size<0 || directory>=uint64_t(size)) return false;
        in.seekg(directory);
        std::map<Key,Entry> index;
        for (uint32_t i=0;i<count;++i) {
            uint8_t n,x,y; Entry e{};
            if (!get(in,n) || !get(in,x) || !get(in,y) || !n || n>63 || x>=64 || y>=64 ||
                !get(in,e.offset) || !get(in,e.packed) || !get(in,e.raw) || e.offset<20 || e.offset>=directory ||
                !e.packed || !e.raw || e.packed>directory-e.offset || std::max(e.packed,e.raw)>16*1024*1024) return false;
            std::string map(n,' ');
            if (!in.read(map.data(),n) || !index.emplace(Key{map,y*64+x},e).second) return false;
        }
        if (in.peek()!=std::char_traits<char>::eof()) return false;
        file=path; entries=std::move(index); hasWmo=withWmo;
        pending={};tile.reset();window={};current={};loading={};
        return true;
    }
    unsigned sample(const std::string &map,const float *eye,float &depth) {
        depth=0;
        if (entries.empty() || !std::isfinite(eye[0]) || !std::isfinite(eye[1]) || !std::isfinite(eye[2]) ||
            std::abs(eye[0])>18000 || std::abs(eye[1])>18000) return 0;
        const int gx=grid(eye[1]),gy=grid(eye[0]);
        if (gx<0 || gx>=1024 || gy<0 || gy>=1024) return 0;
        Key key{map,(gy/16)*64+gx/16};
        for (char &ch:key.first) if (ch>='A' && ch<='Z') ch+=32;
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {tile=std::make_shared<Region>(pending.get());} catch (const std::exception &) {tile.reset();}
            current=loading;
        }
        if (key!=current) {
            window={};
            if (!pending.valid()) {
                std::map<int,Entry> nearby;
                const int x=gx/16,y=gy/16;
                for (int j=std::max(0,y-1);j<=std::min(63,y+1);++j)
                    for (int i=std::max(0,x-1);i<=std::min(63,x+1);++i) {
                        const int id=j*64+i;
                        const auto found=entries.find({key.first,id});
                        if (found!=entries.end()) nearby.emplace(id,found->second);
                    }
                if (nearby.empty()) {tile.reset();current=key;return 0;}
                loading=key;
                try {pending=std::async(std::launch::async,[path=file,nearby=std::move(nearby),withWmo=hasWmo]{
                    Region loaded;
                    for (const auto &[id,entry]:nearby) loaded.emplace(id,load(path,id,entry,withWmo));
                    return loaded;
                });} catch (const std::system_error &) {tile.reset();current=key;}
            }
            return 0;
        }
        window={tile};
        const Height h=window.sample(eye[0],eye[1],eye[2],true);
        depth=h.kind?h.surface-eye[2]:0;
        return h.kind;
    }
};
}
