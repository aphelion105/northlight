#pragma once

#include "stock_renderer_frame_x64.h"
#include "stock_precipitation_x64.h"
#include "sky_lighting_decode.h"
#include "../sky/native_cloud_appearance.h"

namespace NorthlightX64World {

inline constexpr uintptr_t StockSkyInfo=0x1e58220;
inline constexpr unsigned StockCloudBandSun=0x120,StockCloudBandLit=0x124,StockCloudBandShade=0x128,StockCloudDensity=0x158;
inline constexpr StockCodeProof StockSkyCloudProofs[]={
    {0x889f9d,7,UINT64_C(0x39e6c1cb0769233b)}, // DNClouds::SetupBumpMap reads lit red.
    {0x889fd7,7,UINT64_C(0x0c9d47e56ef80bff)}, // Lit blue.
    {0x889fee,7,UINT64_C(0x3ad0993ef435f0c0)}, // Sun red.
    {0x88a01b,7,UINT64_C(0xe0d807a8df76afc7)}, // Sun blue.
    {0x88a032,7,UINT64_C(0x1204978fe6774174)}, // Shaded red.
    {0x88a05f,7,UINT64_C(0x96657ce30e1bfd60)}, // Shaded blue.
    {0x88b38e,8,UINT64_C(0x37bd920d02cf2a94)}, // The default cloud density.
    {0x88b19a,8,UINT64_C(0x1e9641bf7bb1bb51)}, // The sky's weather intensity.
};

template<class Reader>
bool verifyStockSkyClouds(Reader&& get,uintptr_t base,ImageRange text,ImageRange data,const Layout& world) {
    return world.sky==StockSkyInfo&&data.contains(world.sky,SkyVisible+sizeof(uint32_t))&&
        verifyStockCode(get,base,text,StockSkyCloudProofs);
}

struct StockSkyCloudBands {
    bool valid=false;
    float density=0;
    float lit[3]{},shade[3]{},sun[3]{};
};

struct StockCloudCover {
    StockPrecipitationSample prior;
    char map[64]{};
    float gathered=0;

    float update(const StockPrecipitationSample& sample,const char (&currentMap)[64]) {
        const uint32_t elapsed=sample.updateTick-prior.updateTick;
        const bool sameWorld=prior.frameSerial&&prior.worldFrame==sample.worldFrame&&!std::strcmp(map,currentMap);
        if(!sameWorld||sample.frameSerial-prior.frameSerial>1||elapsed>5000){
            gathered=0;
            std::memcpy(map,currentMap,sizeof map);
        }else if(sample.frameSerial!=prior.frameSerial){
            gathered=NorthlightCloudAppearance::advance(gathered,
                NorthlightCloudAppearance::weatherCover(sample.kind,sample.intensity),.001f*float(elapsed));
        }
        prior=sample;
        return gathered;
    }
};

inline StockSkyCloudBands decodeStockSkyCloudBands(const unsigned char* sky,size_t size) {
    StockSkyCloudBands out;
    if(size<StockCloudDensity+sizeof(float))return out;
    out.density=NorthlightWmoContext::scalar(sky,StockCloudDensity);
    if(!(out.density>=0.f&&out.density<=1.f))return {};
    const unsigned offsets[]={StockCloudBandLit,StockCloudBandShade,StockCloudBandSun};
    float* colors[]={out.lit,out.shade,out.sun};
    for(unsigned band=0;band<3;++band)
        for(unsigned component=0;component<3;++component)colors[band][component]=sky[offsets[band]+2-component]/255.f;
    out.valid=true;
    return out;
}

} // namespace NorthlightX64World
