#pragma once

// Keep bytecode patchers and sky lighting independent of presentation settings.
namespace NorthlightHdrPipeline {
inline constexpr float ReferenceGrey=.18f;
inline constexpr float ScRgbWhite=80.f;
inline constexpr float scRgb(float nits){return nits/ScRgbWhite;}
}
