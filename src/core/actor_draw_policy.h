#pragma once
#include <cstdlib>

// Use only after the backend has established both states. Alpha testing
// (cutouts) does not enable blending. Grass coverage is a separate pass.
namespace NorthlightActorDraw {
enum class Surface : unsigned char { Opaque, Overlay, Other };
constexpr Surface surface(bool depthWrite,bool blend){
    if(depthWrite==blend)return Surface::Other;
    return depthWrite?Surface::Opaque:Surface::Overlay;
}
// Visibility belongs to the camera pass. A shadow, reflection or emitter
// must still consume the original geometry. A missing proof always draws.
inline bool cameraCulling(){
    static const bool enabled=[]{
        const char* value=std::getenv("NORTHLIGHT_CROWD_CULLING");
        return !(value&&value[0]=='0'&&!value[1]);
    }();
    return enabled;
}
struct CameraDepth {
    bool depthTest=false;
    bool mayWriteDepth=false;
    bool mayWriteStencil=false;
    bool shaderDepth=false;
    // Test coverage before running the material only when a later discard
    // cannot change the contents of the depth or stencil buffer.
    constexpr bool early(bool mayDiscard)const{
        return depthTest&&!shaderDepth&&!mayWriteStencil&&(!mayWriteDepth||!mayDiscard);
    }
    constexpr bool hidden(bool currentZero,bool encloses,bool unbiased,bool nearerWins)const{
        return currentZero&&encloses&&depthTest&&!shaderDepth&&!mayWriteStencil&&unbiased&&nearerWins;
    }
};
}
