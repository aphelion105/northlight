#pragma once
#include "device_effect_targets.h"
#include "tideglass_ground_field.h"
#include "water_liquid_tiles.h"

namespace NorthlightTideglass {
// Copied world frames have no client GroundMap. Trace the same terrain field
// as the other hosts, using the proxy's screen mask for liquid coverage.
class PuddleGround {
    using Field=GroundField<NorthlightLiquidArchive::LiquidTiles>;
    Field field;
    std::unique_ptr<IDirect3DTexture9,NorthlightDeviceEffectTargets::ReleaseSceneResource> bed;
    float origin[2]{};

    bool upload(IDirect3DDevice9* device,const Field::Data& data){
        if(!data.ground)return false;
        constexpr unsigned size=GroundMap::kCells;
        if(!bed){
            IDirect3DTexture9* texture=nullptr;
            if(FAILED(device->CreateTexture(size,size,1,D3DUSAGE_DYNAMIC,D3DFMT_A32B32G32R32F,
                                            D3DPOOL_DEFAULT,&texture,nullptr)))return false;
            bed.reset(texture);
        }
        D3DLOCKED_RECT lock{};
        if(FAILED(bed->LockRect(0,&lock,nullptr,D3DLOCK_DISCARD)))return false;
        for(unsigned y=0;y<size;++y)
            std::memcpy(static_cast<char*>(lock.pBits)+y*lock.Pitch,data.bed.data()+y*size*4,size*4*sizeof(float));
        if(FAILED(bed->UnlockRect(0)))return false;
        std::copy_n(data.origin,2,origin);
        return true;
    }
public:
    void reset(){bed.reset();field.invalidate();}
    bool prepare(IDirect3DDevice9* device,const std::string& map,const float* eye,
                 const std::shared_ptr<const NorthlightGI::BVH>& scene,WaterHostPuddleResources& out){
        if(!scene)return false;
        const auto key=Field::keyAt(map,eye,{},scene);
        field.update(key,{false,true,false},nullptr,[&](const Field::Data& data){return upload(device,data);});
        if(!field.covers(key))return false;
        out.bed=bed.get();
        std::copy_n(origin,2,out.origin);
        return true;
    }
};
}
