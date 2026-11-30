#version 450
#extension GL_GOOGLE_include_directive : require
// Full resolution: Composite's cross-bilateral upsample of the filtered AO. The pipeline blends
// dst * src, so the output multiplies the world colour (debug: the pipeline replaces it).
#include "contact_ao_common.glsl"
layout(location = 0) out vec4 result;

void main()
{
    vec2 uv = gl_FragCoord.xy * ImageAndClip.xy;
    float depth = ReadDepth(uv);
    float ambient = 1.0;
    if (depth < SKY_DEPTH)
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
    // Diagnostics (options.z): 2 = log linear depth, 3 = normals, 4/5 = the bound AO texel under this pixel
    // (4: filtered, 5: raw; the layer binds the matching set).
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
    result = vec4(vec3(ambient), 1.0);
}
