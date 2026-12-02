#pragma once
#include "d3d11_water_program.h"
#include "frame_values.h"

namespace nl11 {
inline void uploadBoatPaths(ID3D11DeviceContext *ctx,Texture &path,const WaterFrameValues &transport,float (&c)[256][4]) {
    if (!transport.boatCount) return;
    WaterWakePoint points[kWaterMaxBoats][kWaterBoatTrailPoints]{};
    for (int i=0;i<transport.boatCount;++i) {
        const auto &boat=transport.boats[i];
        std::copy_n(boat.position,3,c[34+i]); c[34+i][3]=boat.speed;
        std::copy_n(boat.direction,2,c[38+i]); c[38+i][2]=20; c[38+i][3]=6;
        auto *box=c[51+i];
        for (int axis=0;axis<2;++axis) box[axis]=box[axis+2]=boat.position[axis]+27*boat.direction[axis];
        for (int n=0;n<kWaterBoatTrailPoints;++n) {
            auto &point=points[i][n];
            point=boat.trail[std::min(n,std::clamp(boat.trailCount,1,kWaterBoatTrailPoints)-1)];
            box[0]=std::min(box[0],point.x); box[2]=std::max(box[2],point.x);
            box[1]=std::min(box[1],point.y); box[3]=std::max(box[3],point.y);
        }
        box[0]-=150; box[1]-=150; box[2]+=150; box[3]+=150;
    }
    ctx->UpdateSubresource(path.texture.Get(),0,nullptr,points,sizeof points[0],0);
}
}
