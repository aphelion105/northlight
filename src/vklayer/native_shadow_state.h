#pragma once
#include <cstdint>

namespace nlvk {
// nativeShadowOwned is true when the layer may draw its own sun shadows: the client's shadow producer is verified, readable and at level 0 (off).
// Unverified, unreadable or on means the client's producer owns the maps and the layer stays off. Read only, never written.
struct NativeShadow {bool verified=false,readable=false;unsigned runtime=0;};
constexpr bool nativeShadowOwned(const NativeShadow& s){return s.verified&&s.readable&&s.runtime==0;}
struct NativeShadowChange {
    int owned=-1,readable=-1;
    bool update(const NativeShadow& s){
        const int o=nativeShadowOwned(s),r=s.readable;
        if(o==owned&&r==readable)return false;
        owned=o;readable=r;return true;
    }
};
} // namespace nlvk
