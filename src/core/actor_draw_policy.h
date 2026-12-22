#pragma once
#include <cstdlib>

// A faded actor can write depth both in a colourless prepass and in its
// blended colour pass. Neither supplies an opaque material or a caster.
// Alpha testing (cutouts) does not enable blending. Grass has its own pass.
namespace NorthlightActorDraw {
enum class Surface : unsigned char { Opaque, Overlay, Other };
constexpr bool opaqueColor(bool blend,unsigned colorWrite){
    return !blend&&(colorWrite&7)!=0;
}
constexpr Surface surface(bool depthWrite,bool blend,unsigned colorWrite){
    if(depthWrite)return opaqueColor(blend,colorWrite)?Surface::Opaque:Surface::Other;
    return blend&&(colorWrite&7)?Surface::Overlay:Surface::Other;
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
