#pragma once
// World matrix of one palette bone. Pure float math, free of D3D9 types, so the D3D9 renderer and
// the Vulkan layer share it (rigid_geometry.h re-exports it as NorthlightRigidGeometry::worldBone).
#include <cmath>
namespace NorthlightRigidBone {
// rows = the bone's three view-space rows (c31+3b.., translation in w), inverseView = the capture's
// view->world. Output: the world images of the three model axes (9), then of the model origin (3).
// Camera motion changes the rows but not this result.
inline bool worldBone(const float* rows,const float* inverseView,float* out){
    for(unsigned a=0;a<3;++a)for(unsigned w=0;w<3;++w)out[a*3+w]=rows[a]*inverseView[w]+rows[4+a]*inverseView[4+w]+rows[8+a]*inverseView[8+w];
    for(unsigned w=0;w<3;++w)out[9+w]=rows[3]*inverseView[w]+rows[7]*inverseView[4+w]+rows[11]*inverseView[8+w]+inverseView[12+w];
    for(unsigned k=0;k<12;++k)if(!std::isfinite(out[k]))return false;
    return true;
}
}
