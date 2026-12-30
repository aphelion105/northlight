#pragma once
#include <cstddef>

namespace NorthlightDetailShadow {
inline bool straightAlpha(bool knownPixel,bool sourceAlpha,bool inverseAlpha,bool add){
    return knownPixel&&sourceAlpha&&inverseAlpha&&add;
}
// Only the native straight-alpha material gets a blended shadow exception.
// Numeric values are the stable D3DBLEND/D3DBLENDOP wire values.
inline bool blendedMaterial(bool knownPixel,unsigned source,unsigned destination,unsigned operation){
    return straightAlpha(knownPixel,source==5,destination==6,operation==1);
}
struct Budget {
    // 8,192 is a per-draw safety limit, not a whole visible meadow.
    // Storage remains split across the ordinary guarded replay snapshots.
    static constexpr unsigned MaxDraws=128,MaxDrawVertices=8192,MaxVertices=131072;
    static constexpr std::size_t MaxBytes=8u*1024u*1024u;
    unsigned attempts=0,readVertices=0,draws=0,vertices=0;std::size_t bytes=0,readBytes=0;
    bool room(unsigned count)const{return count&&count<=MaxDrawVertices&&attempts<MaxDraws&&count<=MaxVertices-readVertices&&readBytes<MaxBytes;}
    bool reserve(unsigned count,std::size_t size){if(!room(count)||size>MaxBytes-readBytes)return false;++attempts;readVertices+=count;readBytes+=size;return true;}
    bool take(unsigned count,std::size_t size){
        if(!count||count>MaxDrawVertices||draws>=MaxDraws||count>MaxVertices-vertices||size>MaxBytes-bytes)return false;
        ++draws;vertices+=count;bytes+=size;return true;
    }
};
}
