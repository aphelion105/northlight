#version 450
#extension GL_GOOGLE_include_directive : require
// Half resolution: raw contact AO (AOImpl in effects.hlsl, the 8-tap path without colour bounce).
#include "contact_ao_common.glsl"
layout(location = 0) out vec4 result;

const vec2 kernel[8] = vec2[8](
    vec2( 0.3234,  0.1339), vec2(-0.2488,  0.6005),
    vec2(-0.8315, -0.3444), vec2( 0.3827, -0.9239),
    vec2( 0.8315, -0.3444), vec2( 0.2488,  0.6005),
    vec2(-0.3234,  0.1339), vec2(-0.3827, -0.9239));

void main()
{
    vec2 size = 1.0 / ImageAndClip.xy;
    vec2 uv = DepthTexelUV(gl_FragCoord.xy / AmbientSize(), size);
    float d = ReadDepth(uv);
    if (d >= SKY_DEPTH || IsWater(uv)) { result = vec4(1.0); return; }

    vec3 p = Position(uv, d);
    vec3 normal = SurfaceNormal(uv, p);
    float radius = max(Options.y, 0.05);
    vec2 uvRadius = 0.5 * radius * Lighting.xy / max(p.z, ImageAndClip.z);
    uvRadius = clamp(uvRadius, ImageAndClip.xy * 2.0, vec2(0.05));
    // Interleaved gradient noise on the AO texel index rotates the kernel per pixel.
    vec2 pixel = uv * size;
    vec2 rot = fract(vec2(52.9829189, 37.4136) * fract(dot(pixel, vec2(0.03355528, 0.002918575)))) * 2.0 - 1.0;
    rot *= inversesqrt(max(dot(rot, rot), 1e-4));
    vec2 axisX = rot * uvRadius, axisY = vec2(-rot.y, rot.x) * uvRadius;

    float obscurance = 0.0;
    for (int band = 0; band < 8; ++band)
    {
        vec2 k = kernel[band];
        vec2 suv = uv + k.x * axisX + k.y * axisY;
        float sd = ReadDepth(suv);
        vec3 v = Position(suv, sd) - p;
        float dist2 = dot(v, v);
        float dist = sqrt(max(dist2, 1e-12));
        float horizon = clamp((dot(normal, v / dist) - 0.08) / 0.92, 0.0, 1.0);
        float range = clamp(1.0 - dist / radius, 0.0, 1.0); range *= range;
        float valid = (sd < SKY_DEPTH && dist2 > 1e-10 && suv.x > 0.0 && suv.y > 0.0 && suv.x < 1.0 && suv.y < 1.0) ? 1.0 : 0.0;
        obscurance += horizon * range * valid;
    }
    result = vec4(clamp(1.0 - Lighting.z * obscurance * 0.25, 0.0, 1.0));
}
