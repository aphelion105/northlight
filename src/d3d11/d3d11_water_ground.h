#pragma once
#include "d3d11_liquid_tiles.h"
#include "../water/tideglass_ground_field.h"

namespace nl11 {
struct WaterGround {
    using BVH=NorthlightGI::BVH;
    using Field=NorthlightTideglass::GroundField<LiquidTiles>;
    Field field;
    Texture bed,shore,waterOnly;
    bool mixed=false,shoreCurrent=false;
    float shoreMinDepth=1.e30f;
    ID3D11ShaderResourceView* causticBed() const { return (mixed?waterOnly:bed).srv.Get(); }
    float origin[2]{};
    bool update(ID3D11Device *d,ID3D11DeviceContext *ctx,const std::string &map,const float *eye,
                const LiquidTiles::Window &window,const std::shared_ptr<const BVH> &scene,float (&rows)[256][4],bool coarse=false,
                bool terrainOnly=false) {
        const bool distances=!coarse && !terrainOnly;
        const auto wanted=Field::keyAt(map,eye,window,scene);
        field.update(wanted,{coarse,terrainOnly,distances,false,distances},[]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);},
            [&](Field::Data &data) {
                const auto n=GroundMap::kCells;
                const bool known=terrainOnly?data.ground:data.liquid;
                if (known && !bed.srv) bed.create(d,n,n,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false);
                if (known && distances && !shore.srv) shore.create(d,n,n,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false);
                if (!known || !bed.srv || (distances && !shore.srv)) return false;
                std::copy_n(data.origin,2,origin);
                ctx->UpdateSubresource(bed.texture.Get(),0,nullptr,data.bed.data(),n*16,0);
                if (distances) {
                    ctx->UpdateSubresource(shore.texture.Get(),0,nullptr,data.swash.data(),n*16,0);
                    shoreMinDepth=data.shoreMinDepth;
                }
                mixed=!data.nonWater.empty();
                if (mixed) {
                    // The normal upload is complete. Only the bounce pass reads this filtered copy.
                    constexpr auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
                    if (!waterOnly.srv) waterOnly.create(d,n,n,fmt,fmt,{1,0},false);
                    if (waterOnly.srv) {
                        GroundMap::FilterCaustics(data.bed.data(),data.nonWater.data(),n*n);
                        ctx->UpdateSubresource(waterOnly.texture.Get(),0,nullptr,data.bed.data(),n*16,0);
                    }
                }
                return true;
            });
        shoreCurrent=distances && field.coversShore(wanted);
        if (!field.covers(wanted)) return false;
        if (coarse) {
            rows[90][0]=origin[0];rows[90][1]=origin[1];rows[90][2]=.25f/GroundMap::kArea;return true;
        }
        NorthlightTideglass::groundFieldRows(rows,origin);
        return true;
    }
};
}
