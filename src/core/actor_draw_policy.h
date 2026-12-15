#pragma once

// Use only after the backend has established both states. Alpha testing
// (cutouts) does not enable blending. Grass coverage is a separate pass.
namespace NorthlightActorDraw {
enum class Surface : unsigned char { Opaque, Overlay, Other };
constexpr Surface surface(bool depthWrite,bool blend){
    if(depthWrite==blend)return Surface::Other;
    return depthWrite?Surface::Opaque:Surface::Overlay;
}
}
