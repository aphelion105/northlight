#pragma once

#include "frame_state.h"

namespace nlvk {
// Reconstruct view XYZ from verified stock clip X/Y/W, mirror the world
// point about the horizontal water plane, then project from the active eye.
// The transform is column-major for the recorded M2 vertex wrapper.
inline bool tideglassActorMirrorMatrix(const FrameState& state,float height,float (&matrix)[4][4]){
    const auto& p=state.projection;
    if(!state.camera||!state.projectionLive||!std::isfinite(height)||!std::isfinite(state.position[2])||
       !(state.position[2]-height>.01f)||!(p.px>0&&p.py>0&&p.nearZ>0&&p.farZ>p.nearZ)||
       !std::isfinite(p.px)||!std::isfinite(p.py)||!std::isfinite(p.farZ))return false;
    const float lift=2.f*(height-state.position[2]);
    const float a=p.farZ/(p.farZ-p.nearZ),b=-p.nearZ*a;
    const float sourceScale[3]={1.f/p.px,-1.f/p.py,1.f};
    std::memset(matrix,0,sizeof matrix);
    for(unsigned i=0;i<4;++i){
        float view[3]{};
        for(unsigned j=0;j<3;++j){
            const auto* axis=&state.inverseView[j*4];
            // Reflection in world Z is the identity minus twice the Z projection.
            view[j]=i<3?sourceScale[i]*((i==j?1.f:0.f)-2.f*state.inverseView[i*4+2]*axis[2]):lift*axis[2];
        }
        matrix[i][0]=p.px*view[0];matrix[i][1]=-p.py*view[1];
        matrix[i][2]=a*view[2]+(i==3?b:0.f);matrix[i][3]=view[2];
        for(float value:matrix[i])if(!std::isfinite(value))return false;
    }
    return true;
}
}
