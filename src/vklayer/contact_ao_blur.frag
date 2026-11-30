#version 450
#extension GL_GOOGLE_include_directive : require
// Half resolution: the 5x5 plane- and tangent-guarded AO filter (aoBlur in effects.hlsl).
#include "contact_ao_common.glsl"
layout(location = 0) out vec4 result;

void main()
{
    vec2 uv = gl_FragCoord.xy / AmbientSize();
    vec2 tapStep = 2.0 * ImageAndClip.xy;
    float raw = textureLod(Ambient, uv, 0.0).r;
    float minAO = 0.0;
    if (raw > 0.995)
    {
        minAO = 1.0;
        for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
        {
            vec2 footprint = min(vec2(x, y) * 2.0 - 1.5, vec2(2.0));
            minAO = min(minAO, textureLod(AmbientLinear, uv + footprint * tapStep, 0.0).r);
        }
    }
    if (minAO >= 0.9995) { result = vec4(raw); return; }
    vec2 size = 1.0 / ImageAndClip.xy;
    vec2 cuv = DepthTexelUV(uv, size);
    float d = ReadDepth(cuv);
    if (d >= SKY_DEPTH || IsWater(cuv)) { result = vec4(raw); return; }
    vec3 p = Position(cuv, d);
    vec3 n = SurfaceNormal(cuv, p);
    vec2 tangentStep = abs(n.x) > abs(n.y) ? vec2(ImageAndClip.x, 0) : vec2(0, ImageAndClip.y);
    vec2 invFocal = 1.0 / Lighting.xy;
    float planeScale = 2.0 / max(0.025, min(Options.y * 0.1, p.z * 0.002));
    float sumAO = 0.0, sumWeight = 0.0;
    for (int y = 0; y < 5; ++y)
    {
        float rowUV = uv.y + float(y - 2) * tapStep.y;
        float rowCenter = DepthTexelUV(vec2(uv.x, rowUV), size).y;
        float rowWeight = abs(y - 2) > 1 ? 0.5 : 1.0;
        for (int x = 0; x < 5; ++x)
        {
            vec2 tapUV = vec2(uv.x + float(x - 2) * tapStep.x, rowUV);
            vec2 quv = vec2(DepthTexelUV(tapUV, size).x, rowCenter);
            float qd = ReadDepth(quv);
            vec3 q = PositionInv(quv, qd, invFocal);
            float weight = (abs(x - 2) > 1 ? 0.5 : 1.0) * rowWeight;
            weight *= exp2(-abs(dot(q - p, n)) * planeScale);
            vec3 tangent = PositionInv(quv + tangentStep, ReadDepth(quv + tangentStep), invFocal) - q;
            float tangentOff = dot(tangent, n);
            weight *= clamp(1.0 - 2.0 * tangentOff * tangentOff / max(dot(tangent, tangent), 1e-20), 0.0, 1.0);
            weight *= qd < SKY_DEPTH && !IsWater(quv) ? 1.0 : 0.0;   // sky and water taps carry no AO
            sumAO += textureLod(Ambient, tapUV, 0.0).r * weight;
            sumWeight += weight;
        }
    }
    result = vec4(sumWeight > 1e-5 ? sumAO / sumWeight : raw);
}
