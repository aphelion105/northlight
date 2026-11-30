#version 450
#extension GL_GOOGLE_include_directive : require
// Full resolution: Composite's cross-bilateral upsample of the filtered AO, then its effect coverage.
// The pipeline blends src.rgb + dst * src.a: with keep = ao + (1 - ao) * coverage the world colour c
// becomes c * keep + e * (1 - keep), so effect alpha layers keep their share of c and the additive
// effect light e loses no AO (debug: the pipeline replaces the colour). The fog the game mixed in,
// F = (1 - T) fogColor at the pixel's view depth, is lit by the sky, not occluded: as Composite's
// lit = (c - F) ao + F, it is added back as F (1 - keep). The proxy's min(F, c) is left out: the blend cannot
// read c, and a fogged surface has c = T X + (1 - T) fogColor >= F.
#include "contact_ao_common.glsl"
layout(location = 0) out vec4 result;

void main()
{
    vec2 uv = gl_FragCoord.xy * ImageAndClip.xy;
    float depth = ReadDepth(uv);
    float ambient = 1.0;
    if (depth < SKY_DEPTH && !IsWater(uv))
    {
        vec3 p = Position(uv, depth);
        vec3 n = NeighbourNormal(uv, p);
        vec2 ambientSize = AmbientSize();
        vec2 ambientTexel = 1.0 / ambientSize;
        vec2 ambientCenter = (floor(uv * ambientSize) + 0.5) * ambientTexel + 0.25 * ImageAndClip.xy;
        const vec2 taps[5] = vec2[5](vec2(0, 0), vec2(-1, 0), vec2(1, 0), vec2(0, -1), vec2(0, 1));
        float sum = 0.0, sumWeight = 0.0;
        for (int j = 0; j < 5; ++j)
        {
            vec2 auv = ambientCenter + taps[j] * ambientTexel;
            float ad = ReadDepth(auv);
            if (ad < SKY_DEPTH)
            {
                vec3 q = Position(auv, ad);
                vec3 qn = NeighbourNormal(auv, q);
                float planeDistance = abs(dot(q - p, n));
                float depthTolerance = max(0.025, min(Options.y * 0.1, p.z * 0.002));
                float normalAgreement = clamp(dot(n, qn), 0.0, 1.0);
                float weight = exp2(-planeDistance / depthTolerance * 2.0) * normalAgreement * normalAgreement;
                weight *= j == 0 ? 2.0 : 1.0;
                sum += textureLod(Ambient, auv, 0.0).r * weight;
                sumWeight += weight;
            }
        }
        ambient = sumWeight > 0.00001 ? sum / sumWeight : 1.0;
    }
    vec3 fogPart = vec3(0.0);
    float fogShare = 0.0;
    if (LegacyFog.w > 0.5 && depth < SKY_DEPTH)
    {
        float base = max(LinearDepth(depth) * LegacyFog.x + LegacyFog.y, 0.0);
        float visibility = base == 0.0 ? 0.0 : min(pow(base, LegacyFog.z), 1.0);
        fogShare = 1.0 - visibility;
        fogPart = fogShare * LegacyFogColor.rgb;
    }
    vec4 effect = clamp(textureLod(EffectMask, uv, 0.0), 0.0, 1.0);
    float keep = ambient + (1.0 - ambient) * effect.a;
    // Diagnostics (options.z): 1 = the AO term after the masks, 2 = log linear depth, 3 = normals,
    // 4/5 = the bound AO texel under this pixel (4: filtered, 5: raw; the layer binds the matching set),
    // 6 = the masks (red: effect coverage, green: additive effect light, blue: water), 7 = the fog share
    // (1 - T: black where the game's fog adds nothing, white where it hides the surface).
    if (Options.z > 6.5)
    {
        result = vec4(vec3(fogShare), 1.0);
        return;
    }
    if (Options.z > 5.5)
    {
        result = vec4(effect.a, max(max(effect.r, effect.g), effect.b), textureLod(WaterMask, uv, 0.0).r, 1.0);
        return;
    }
    if (Options.z > 3.5) { result = vec4(vec3(textureLod(Ambient, uv, 0.0).r), 1.0); return; }
    if (Options.z > 2.5)
    {
        result = vec4(depth < SKY_DEPTH ? NeighbourNormal(uv, Position(uv, depth)) * 0.5 + 0.5 : vec3(0.0), 1.0);
        return;
    }
    if (Options.z > 1.5)
    {
        float raw = textureLod(Depth, uv, 0.0).r;
        float viewDepth = clamp(log2(1.0 + LinearDepth(depth)) / log2(1.0 + ImageAndClip.w), 0.0, 1.0);
        // red: log view depth, green: sky (normalised depth >= SKY_DEPTH), blue: raw depth above .94
        result = vec4(viewDepth, depth >= SKY_DEPTH ? 1.0 : 0.0, raw > 0.94 ? 1.0 : 0.0, 1.0);
        return;
    }
    if (Options.z > 0.5) { result = vec4(vec3(keep), 1.0); return; }
    result = vec4((effect.rgb + fogPart) * (1.0 - keep), keep);
}
