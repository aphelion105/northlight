#pragma once
// The imported-fog froxel atlas: the view volume cut into 16x16-pixel columns by 64 depth slices, stored as one
// tiled 2D image (8x8 tiles of one slice each). A compute pass fills it; the history below decides when last
// frame's atlas can be reprojected into this frame's. This header keeps the admission and the reprojection rows
// free of Vulkan and D3D9 so the Native Vulkan patch and the Vulkan layer share one rule.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace NorthlightAtmosphereFroxels {
constexpr unsigned Slices=64,TilesPerRow=8,CellPixels=16,MaxMove=40;

// Camera constants rows (the AtmosphereVolume register bank) this helper reads.
constexpr unsigned ProjectionRow=1,BasisRow=3,EyeRow=6,RangeRow=41;

// What the atlas that is now history was built from. `camera` holds rows 3..6 of that frame's constants: the three
// camera basis rows and the eye.
struct History {
    float camera[4][4]={};
    float projection[2]={};
    float range=0;
    uint64_t frame=0;
    int32_t map=-1;
    uintptr_t region=0;
    unsigned lightingMode=0;
    bool valid=false;
};

inline unsigned columns(unsigned width){return (width+CellPixels-1)/CellPixels;}
inline unsigned rows(unsigned height){return (height+CellPixels-1)/CellPixels;}
inline unsigned atlasWidth(unsigned width){return columns(width)*TilesPerRow;}
inline unsigned atlasHeight(unsigned height){return rows(height)*TilesPerRow;}

// True when last frame's atlas may be reprojected: it was recorded on the previous frame, for the same map, region
// and lighting, and the eye moved at most MaxMove. `displacement` is the eye move either way. Consumes `valid`: a
// caller that rejects history for its own reason still reseeds it through record().
inline bool admit(History& h,const float (*camera)[4],uint64_t frame,int32_t map,uintptr_t region,unsigned lightingMode,
                  float (&displacement)[3]){
    for(unsigned i=0;i<3;++i)displacement[i]=camera[EyeRow][i]-h.camera[3][i];
    const float squared=displacement[0]*displacement[0]+displacement[1]*displacement[1]+displacement[2]*displacement[2];
    return std::exchange(h.valid,false)&&frame-h.frame==1&&h.map==map&&h.region==region&&h.lightingMode==lightingMode&&
           squared<=float(MaxMove)*float(MaxMove);
}

// The seven constant rows of the reprojection pass: this frame's basis, projection and range, the eye move and last
// frame's range, then last frame's basis and projection.
inline void reprojectRows(const History& h,const float (*camera)[4],const float (&displacement)[3],float (&rows)[7][4]){
    std::memcpy(rows,camera+BasisRow,3*sizeof rows[0]);
    rows[0][3]=camera[ProjectionRow][0];
    rows[1][3]=camera[ProjectionRow][1];
    rows[2][3]=camera[RangeRow][3];
    for(unsigned i=0;i<3;++i)rows[3][i]=displacement[i];
    rows[3][3]=h.range;
    std::memcpy(rows+4,h.camera,3*sizeof rows[0]);
    rows[4][3]=h.projection[0];
    rows[5][3]=h.projection[1];
    rows[6][3]=0.f;
}

// Remembers the frame whose atlas now holds the history. Call after every pass that produced it succeeded.
inline void record(History& h,const float (*camera)[4],uint64_t frame,int32_t map,uintptr_t region,unsigned lightingMode){
    std::memcpy(h.camera,camera+BasisRow,sizeof h.camera);
    h.projection[0]=camera[ProjectionRow][0];
    h.projection[1]=camera[ProjectionRow][1];
    h.range=camera[RangeRow][3];
    h.frame=frame;
    h.map=map;
    h.region=region;
    h.lightingMode=lightingMode;
    h.valid=true;
}
}
