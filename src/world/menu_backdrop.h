#pragma once
#include <cmath>

// Menu backdrop lighting proof and fixed camera basis, shared by the D3D11 and Vulkan backends.
namespace NorthlightMenuBackdrop {
struct Light { float direction[3],direct[3],ambient[3]; };

// The engine supplies view-space lighting. Convert to the same Z-up basis as the mesh.
inline bool lighting(const float *direct,const float *ambient,const float *direction,Light &out) {
    const float length=std::hypot(direction[0],direction[1],direction[2]);
    if (!(length>.98f && length<1.02f)) return false;
    for (unsigned i=0;i<3;++i)
        if (!(direct[i]>=0 && direct[i]<=1 && ambient[i]>=0 && ambient[i]<=4)) return false;
    const float localDirection[]={-direction[0]/length,direction[2]/length,-direction[1]/length};
    for (unsigned i=0;i<3;++i) {
        out.direction[i]=localDirection[i];
        out.direct[i]=direct[i];
        out.ambient[i]=ambient[i];
    }
    return true;
}

// Stock Model2 effect rows overlap at the ends. Require that packing before using a capture.
inline bool lighting(const float (&native)[31][4],Light &out) {
    const auto &direct=native[10],&ambient=native[11],&direction=native[12];
    if (!(std::abs(direct[3]-ambient[0])<.001f && std::abs(ambient[3]-direction[0])<.001f)) return false;
    return lighting(direct,ambient,direction,out);
}

// Stock Model2 supplies view-space vertices. Use a right-handed local basis with Z up.
inline const float (&viewRows())[16] {
    static constexpr float view[16]={1,0,0,0,0,0,1,0,0,-1,0,0,0,0,0,1};
    return view;
}
}
