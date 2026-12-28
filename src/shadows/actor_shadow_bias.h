#pragma once

// Directional caster slope in shadow texels. The detail map has four times
// the linear resolution of the near cascade. Point and flash maps are separate.
namespace NorthlightActorShadowMap {
inline constexpr float slopeBias(bool detail){return detail?6.f:2.5f;}
}
