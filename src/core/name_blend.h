#pragma once
// Backend-neutral world-name blend test, shared by the D3D9 proxy (name_stencil.h) and the Vulkan layer (vklayer_logic.h).
// A name draw writes RGB with normal alpha blending: a SRCALPHA source and a destination that is neither ZERO (effectively opaque)
// nor a SRCCOLOR modulate.
namespace NorthlightNameBlend {
enum class Factor {Zero, SrcColor, SrcAlpha, Other};
constexpr bool name(bool rgbWritten,bool blendOn,Factor src,Factor dst){
    return rgbWritten&&blendOn&&src==Factor::SrcAlpha&&dst!=Factor::Zero&&dst!=Factor::SrcColor;
}
}
