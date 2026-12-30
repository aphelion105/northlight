// Visibility Bitmask Ambient Occlusion (VBAO / SSAOVB) for x64 Vulkan (SPIR-V) and D3D11 (ps_5_0).
// Based on Therrien et al., "Screen Space Indirect Lighting with Visibility Bitmask" (CDRIN).
// Kept separate from effects.hlsl so D3D9 ps_3_0 shader sources and bytecode hashes stay unchanged.
#include "effects.hlsl"

#define VBAO_SECTOR_COUNT 32u

uint VBAOUpdateSectors(float u0, float u1, uint bitmask)
{
    float uMin = saturate(min(u0, u1));
    float uMax = saturate(max(u0, u1));
    uint startBit = min((uint)(uMin * (float)VBAO_SECTOR_COUNT + 0.5), VBAO_SECTOR_COUNT);
    uint endBit = min((uint)(uMax * (float)VBAO_SECTOR_COUNT + 0.5), VBAO_SECTOR_COUNT);
    if (endBit <= startBit) return bitmask;
    uint count = endBit - startBit;
    uint span = count >= VBAO_SECTOR_COUNT ? 0xFFFFFFFFu : ((1u << count) - 1u);
    return bitmask | (span << startBit);
}

// Map a 3D view-space sample vector into the slice plane's cosine-weighted CDF coordinate:
//   u = (1 + sin(theta)) / 2 in [0, 1], where theta is the angle from the projected normal.
// Each of the 32 sectors then represents an equal 1/32 share of cosine-weighted irradiance,
// so countbits(bitmask) / 32.0 evaluates the cosine-weighted hemisphere integral directly.
float VBAOCosineSectorU(float3 delta, float3 pnHat, float3 pnTangent, float horizonSide)
{
    float c = dot(delta, pnHat);
    if (c <= 0.0) return horizonSide > 0.0 ? 1.0 : 0.0;
    float t = dot(delta, pnTangent);
    float sinTheta = t * rsqrt(max(c * c + t * t, 1e-12));
    return saturate(0.5 * (1.0 + sinTheta));
}

float VBAOQuality(float2 uv, int quality)
{
    uv = DepthTexelUV(uv, 1.0 / ImageAndClip.xy);
    float d = ReadDepth(uv);
    if (d >= SKY_DEPTH || IsWater(uv, d) || Lighting.z <= 0.0) return 1.0;

    float3 p = Position(uv, d);
    float3 normal = SurfaceNormal(uv, p);
    float radius = Options.y;
    float2 uvRadius = 0.5 * radius * Lighting.xy / p.z;
    uvRadius *= min(1.0, 0.25 / max(uvRadius.x, uvRadius.y));
    if (max(uvRadius.x / ImageAndClip.x, uvRadius.y / ImageAndClip.y) < 0.79) return 1.0;

    normal *= dot(normal, p) > 0.0 ? -1.0 : 1.0;

    const int slices = quality == 0 ? 4 : quality == 1 ? 3 : 2;
    const int steps = quality == 0 ? 6 : quality == 1 ? 5 : 4;
    const float invSteps = 1.0 / (float)steps;
    const float angularPeriod = 3.14159265359 / (float)slices;
    float2 rotation = AORotation(uv, angularPeriod);

    // Per-pixel step jitter breaks up discrete sector/step banding on thin occluders.
    float stepJitter = frac(52.9829189 * frac(dot(floor(uv / ImageAndClip.xy * 0.5), float2(0.06711056, 0.00583715)) + 0.37));

    float3 view = -p * rsqrt(max(dot(p, p), 1e-12));
    float obscurance = 0.0;
    float openWeight = 0.0;

    [loop] for (int slice = 0; slice < slices; ++slice)
    {
        float angle = (float)slice * angularPeriod;
        float2 v = float2(cos(angle), sin(angle));
        float2 direction = float2(v.x * rotation.x - v.y * rotation.y, v.x * rotation.y + v.y * rotation.x);

        float3 sliceDirection = float3(direction.x, -direction.y, 0.0);
        float3 tangent = sliceDirection - view * dot(sliceDirection, view);
        float tangentLen = rsqrt(max(dot(tangent, tangent), 1e-12));
        tangent *= tangentLen;
        float3 axis = cross(tangent, view);
        axis *= rsqrt(max(dot(axis, axis), 1e-12));

        float3 projected = normal - axis * dot(normal, axis);
        float invProjectedLen = rsqrt(max(dot(projected, projected), 1e-12));
        float projectedLength = 1.0 / invProjectedLen;
        float3 pnHat = projected * invProjectedLen;
        float cosine = saturate(dot(pnHat, view));
        float sine = (dot(tangent, pnHat) >= 0.0 ? 1.0 : -1.0) * sqrt(max(1.0 - cosine * cosine, 0.0));
        // Orthonormal tangent in the slice plane, perpendicular to pnHat.
        float3 pnTangent = cosine * tangent - sine * view;

        uint bitmask = 0u;

        [loop] for (int step = 0; step < steps; ++step)
        {
            float sr = ((float)step + 0.5 + 0.5 * stepJitter) * invSteps;
            float2 offset = direction * uvRadius * (sr * sr);
            [branch] if (any(abs(offset) > 0.51 * ImageAndClip.xy))
            {
                float4 a = AOSample(uv + offset);
                float4 b = AOSample(uv - offset);

                [unroll] for (int side = 0; side < 2; ++side)
                {
                    float4 q = side == 0 ? a : b;
                    float horizonSide = side == 0 ? 1.0 : -1.0;
                    [branch] if (q.w > 0.0)
                    {
                        float3 delta = q.xyz - p;
                        float dist2 = dot(delta, delta);
                        float invDist = rsqrt(max(dist2, 1e-12));
                        float dist = 1.0 / invDist;
                        if (dist > 0.00001 && dot(normal, delta) > 0.08 * dist)
                        {
                            float weight = saturate((radius - dist) / (radius * 0.5));
                            if (weight > 0.0)
                            {
                                // Distance-scaled virtual thickness: thin enough to let light pass behind
                                // fences, foliage, railings, and limbs, yet thick enough to keep wall AO solid.
                                float thickness = clamp(0.18 * radius + 0.04 * dist, 0.12, 0.65 * radius);
                                float3 qRay = q.xyz * rsqrt(max(dot(q.xyz, q.xyz), 1e-12));
                                float3 deltaBack = delta + qRay * thickness;

                                float uFront = VBAOCosineSectorU(delta, pnHat, pnTangent, horizonSide);
                                float uBack = VBAOCosineSectorU(deltaBack, pnHat, pnTangent, horizonSide);
                                float uFrontWeighted = lerp(uBack, uFront, weight);
                                bitmask = VBAOUpdateSectors(uFrontWeighted, uBack, bitmask);
                            }
                        }
                    }
                }
            }
        }

        float occluded = (float)countbits(bitmask) * (1.0 / (float)VBAO_SECTOR_COUNT);
        obscurance += projectedLength * occluded;
        openWeight += projectedLength;
    }

    return saturate(1.0 - Lighting.z * obscurance / max(openWeight, 0.00001));
}

float4 VBAOOnly(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 0)); }
float4 VBAOOnlyMedium(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 1)); }
float4 VBAOOnlyLow(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 2)); }
