#pragma once
#include "../world/water_liquid_tiles.h"
#include <memory>
#include <tuple>

namespace NorthlightLiquidArchive {
// Height ranges of each liquid around the camera, one entry per 25/6 yard cell of a 3x3 tile window.
// Rows hold the water and slime ranges in the left half and the magma range in the right half.
struct LiquidMedia {
    static constexpr int Side=384,Width=Side*2;
    static constexpr double Unit=25./6.,Zero=Unit*8*512;
    static constexpr float Empty=1e9f;
    int startX=0,startY=0;
    bool slime=false,magma=false;
    std::vector<std::array<float,4>> texels;

    static std::shared_ptr<const LiquidMedia> build(const LiquidTiles::Region& region){
        auto media=std::make_shared<LiquidMedia>();
        int west=64,north=64;
        for(const auto& tile:region){west=std::min(west,tile.first%64);north=std::min(north,tile.first/64);}
        media->startX=west*128;media->startY=north*128;
        for(const auto& [id,tile]:region)for(int index=0;index<256;++index){
            const int left=(id%64)*128+(index%16)*8,top=(id/64)*128+(index/16)*8;
            if(left-media->startX>=Side||top-media->startY>=Side)continue;
            for(const auto& cell:(*tile)[size_t(index)].terrain)
                for(int j=0;j<cell.h;++j)for(int i=0;i<cell.w;++i){
                    if(!(cell.mask&(uint64_t(1)<<(j*cell.w+i))))continue;
                    float low=cell.surface[0],high=low;
                    if(cell.n!=1){
                        const float* s=cell.surface+j*(cell.w+1)+i;
                        std::tie(low,high)=std::minmax({s[0],s[1],s[cell.w+1],s[cell.w+2]});
                    }
                    media->add(cell.kind,left+cell.u+i,top+cell.v+j,low,high);
                }
            for(const auto& cell:(*tile)[size_t(index)].indoors){
                const auto& c=cell.corners;
                const auto [x0,x1]=std::minmax({c[0][0],c[1][0],c[2][0],c[3][0]});
                const auto [y0,y1]=std::minmax({c[0][1],c[1][1],c[2][1],c[3][1]});
                const auto [low,high]=std::minmax({c[0][2],c[1][2],c[2][2],c[3][2]});
                for(int y=std::max(top,grid(x1));y<=std::min(top+7,grid(x0));++y)
                    for(int x=std::max(left,grid(y1));x<=std::min(left+7,grid(y0));++x)media->add(cell.kind,x,y,low,high);
            }
        }
        return media;
    }

private:
    static int grid(double coord){return int(std::floor((Zero-coord)/Unit));}
    void add(unsigned kind,int x,int y,float low,float high){
        if(!std::isfinite(low)||!std::isfinite(high))return;
        if(texels.empty())texels.assign(size_t(Width)*Side,{Empty,-Empty,Empty,-Empty});
        slime=slime||kind==3;magma=magma||kind==2;
        auto& texel=texels[size_t(y-startY)*Width+size_t(x-startX)+(kind==2?Side:0)];
        const unsigned channel=kind==3?2:0;
        texel[channel]=std::min(texel[channel],low);
        texel[channel+1]=std::max(texel[channel+1],high);
    }
};
}
