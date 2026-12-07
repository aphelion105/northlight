#pragma once
#include <cmath>

// World position of palette bone 0's origin, free of any graphics API type so the D3D9 renderer and the
// Vulkan layer share it. `rows` are the bone's three vec4 registers (model to view space; their w
// components are the view-space translation) and `inverseView` is the row-vector camera-to-world matrix.
namespace NorthlightPaletteRoot {
inline bool worldFromRows(const float* rows,const float* inverseView,float* world){
    if(!rows||!inverseView)return false;
    const float v[]={rows[3],rows[7],rows[11]};
    for(unsigned axis=0;axis<3;++axis){world[axis]=v[0]*inverseView[axis]+v[1]*inverseView[4+axis]+v[2]*inverseView[8+axis]+inverseView[12+axis];
        if(!std::isfinite(world[axis])||std::fabs(world[axis])>1000000)return false;}
    return true;
}
}
