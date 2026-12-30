#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_GOOGLE_include_directive : require
layout(location = 1) in vec4 fade;
layout(location = 2) in vec4 texcoord0;
layout(location = 11) flat in uint vDrawIndex;
layout(location = 0) out vec4 colour;
layout(std140, set = 4, binding = 0) uniform ShadowPass {
    mat4 lightFromClip;
    vec4 projection[4];
} shadow;
layout(constant_id = 0) const bool blended = false;
layout(set = 0, binding = 0) uniform sampler2D s0;
#include "stock_draw_textures.glsl"
#define float2 vec2
#define frac fract
#include "detail_shadow_alpha.hlsli"
#undef frac
#undef float2

void main() {
    uint base = vDrawIndex != 0u ? draws[vDrawIndex].shadowBaseOffset : 0u;
    // A non-instanced draw has no set-3 record. Its projection lives in the
    // same dynamic uniform block as the original vertex shader.
    if (base == 0u) {
        for (int i = 0; i < 4; ++i)
            if (any(notEqual(regs.v[4+i], shadow.projection[i]))) discard;
    }
    float reference = pixelRegister(16, base).x;
    if (!blended && reference <= 0.0) discard;
    vec2 uv = texcoord0.xy;
    uint slot = textureSlot(0u);
    float alpha = slot != 0u ? texture(bindlessTextures[nonuniformEXT(slot)], uv).a : texture(s0, uv).a;
    if (detailShadowCoverage(uv, alpha, fade.x, reference > 0.0, reference) < 0.0) discard;
    colour = vec4(1.0);
}
