#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"
#include "aurora_bindings.glsl"

// Only proven one- and two-sampler Mod combiners. Bindless calls can mix stars and clouds
// in the same indirect batch, so the proof must follow each fragment's record.
layout(location = 0) in vec4 tint;
layout(location = 2) in vec4 texcoord0;
#ifdef STAR_MASK
layout(location = 3) in vec4 texcoord1;
layout(set = 0, binding = 1) uniform sampler2D mask;
#endif
layout(location = 10) in float fog;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(location = 0) out vec4 colour;

void main() {
    vec2 dx = dFdx(texcoord0.xy), dy = dFdy(texcoord0.xy);
#ifdef STAR_MASK
    vec2 dmx = dFdx(texcoord1.xy), dmy = dFdy(texcoord1.xy);
#endif
    uint index = stockSlot(0u);
    bool star = index == 0u && transfer.style.x > 0.5;
    for (uint i = 0u; i < uint(transfer.style.y); ++i)
        star = star || index == transfer.slots[i / 4u][i % 4u];
    // Separate direct cloud capture excludes stars. For indirect draws
    // regular records attenuate earlier emission in native draw order.
    if (star ? transfer.style.w < -0.5 : transfer.style.w == 0.0) discard;
    vec4 texel = index == 0u ? textureGrad(diffuse, texcoord0.xy, dx, dy)
        : textureGrad(bindlessTextures[nonuniformEXT(index)], texcoord0.xy, dx, dy);
    vec4 source = texel * tint;
#ifdef STAR_MASK
    uint second = stockSlot(1u);
    vec4 modulation = second == 0u ? textureGrad(mask, texcoord1.xy, dmx, dmy)
        : textureGrad(bindlessTextures[nonuniformEXT(second)], texcoord1.xy, dmx, dmy);
    source *= modulation * (transfer.style.z > 2.5 ? 2.0 : 1.0);
#endif
    float alphaRef = nativePixelRow(16u).x;
    if (alphaRef > 0.0 && source.a < alphaRef) discard;
    if (!star) {
        colour = vec4(0.0, 0.0, 0.0, clamp(source.a, 0.0, 1.0));
        return;
    }
    vec3 ambient = nativePixelRow(2u).rgb;
    vec3 native = fog * (source.rgb - ambient) + ambient;
    vec3 radiance = hdrDecode(clamp(native, vec3(0.0), vec3(16.0)));
    colour = vec4(max(radiance - 1.0, vec3(0.0)) + hdrEmitterExcess(radiance), clamp(source.a, 0.0, 1.0));
}
