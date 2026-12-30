#pragma once
#include <cmath>

namespace nlvk {
// The D3D9 half-pixel translation in stock Vulkan can shift a full-size
// viewport by 0.4921875 in either direction. A flipped viewport starts at H.
template<class Viewport> bool sceneViewport(const Viewport& v){
    return v.width>0.f&&std::abs(v.height)>0.f&&std::abs(v.x)<=.5f&&
           std::abs(v.y-(v.height<0.f?-v.height:0.f))<=.5f&&
           v.minDepth==0.f&&v.maxDepth>0.f&&v.maxDepth<=1.f;
}
template<class Viewport> bool sceneViewport(const Viewport& v,unsigned width,unsigned height){
    return sceneViewport(v)&&v.width==float(width)&&std::abs(v.height)==float(height);
}
}
