#pragma once

#include "stock_renderer_frame_x64.h"
#include "stock_precipitation_x64.h"
#include "sky_lighting_decode.h"
#include "../sky/native_cloud_appearance.h"

namespace NorthlightX64World {

inline constexpr unsigned StockCloudBandSun=0x120,StockCloudBandLit=0x124,StockCloudBandShade=0x128,StockCloudDensity=0x158;
template<class Reader>
bool verifyStockSkyClouds(Reader&& get,uintptr_t base,ImageRange text,ImageRange data,const Layout& world,
                          const NorthlightClientBuilds::Sky& build) {
    return build.info&&world.sky==build.info&&data.contains(world.sky,SkyVisible+sizeof(uint32_t))&&
        verifyStockCode(get,base,text,build.proofs);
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
