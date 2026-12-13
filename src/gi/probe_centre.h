#pragma once
#include <cmath>

namespace NorthlightGI {
struct ProbeCentre {float x,y,z;};
// GIProbeAhead: centre the probe window `ahead` yards in front of the eye along the horizontal view
// direction (the third-person camera sits behind the character). 0 = the eye. `viewX/viewY` are the
// camera's forward axis in world space and `handedness` its projection sign. Shared by D3D9 and the layer.
inline ProbeCentre probeCentre(float x,float y,float z,float viewX,float viewY,float handedness,unsigned ahead){
    if(!ahead)return {x,y,z};
    const float vx=viewX*handedness,vy=viewY*handedness,length=std::sqrt(vx*vx+vy*vy);
    if(!(length>1e-3f))return {x,y,z};
    const float scale=float(ahead)/length;
    return {x+vx*scale,y+vy*scale,z};
}
}
