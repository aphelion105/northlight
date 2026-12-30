// Visibility Bitmask Ambient Occlusion (VBAO / SSAOVB), shared by all renderers.
// Based on Therrien et al., "Screen Space Indirect Lighting with Visibility Bitmask" (CDRIN).
#include "effects.hlsl"

#define VBAO_SECTOR_COUNT 32

#ifdef NORTHLIGHT_VBAO_SM3
// ps_3_0 has neither integer bitwise operations nor popcount. Represent each
// bit by a 0/1 lane. Test doubled sector centres against rounded edges:
// lo <= i < hi iff |2*i + 1 - (lo + hi)| < hi - lo. All values are exact.
struct VBAOMask
{
    float4 lanes[VBAO_SECTOR_COUNT / 4];
};

void VBAOUnion(inout VBAOMask mask, float2 edges)
{
    float centre2 = edges.x + edges.y;
    float width = abs(edges.x - edges.y);
    [unroll] for (int i = 0; i < VBAO_SECTOR_COUNT / 4; ++i)
    {
        float4 centres2 = float4(1, 3, 5, 7) + 8.0 * i;
        mask.lanes[i] = abs(centres2 - centre2) < width ? 1.0 : mask.lanes[i];
    }
}

float VBAOCount(VBAOMask mask)
{
    float4 counts = 0.0;
    [unroll] for (int i = 0; i < VBAO_SECTOR_COUNT / 4; ++i) counts += mask.lanes[i];
    return dot(counts, 1.0);
}
#else
#define VBAOMask uint

void VBAOUnion(inout VBAOMask mask, float2 edges)
{
    uint startBit = (uint)min(edges.x, edges.y);
    uint endBit = (uint)max(edges.x, edges.y);
    if (endBit <= startBit) return;
    uint count = endBit - startBit;
    uint span = 0xFFFFFFFFu >> (VBAO_SECTOR_COUNT - count);
    mask |= span << startBit;
}

float VBAOCount(VBAOMask mask) { return (float)countbits(mask); }
#endif

void VBAOUpdateSectors(inout VBAOMask mask, float u0, float u1)
{
    float2 edges = floor(saturate(float2(u0, u1)) * VBAO_SECTOR_COUNT + 0.5);
    VBAOUnion(mask, edges);
}

// Map a 3D view-space sample vector into the slice plane's cosine-weighted CDF coordinate:
//   u = (1 + sin(theta)) / 2 in [0, 1], where theta is the angle from the projected normal.
// Each of the 32 sectors then represents an equal 1/32 share of cosine-weighted irradiance,
// so countbits(bitmask) / 32.0 evaluates the cosine-weighted hemisphere integral directly.
float2 VBAOCosineSectorU(float3 front, float3 back, float3 pnHat, float3 pnTangent, float horizonSide)
{
    float2 c = float2(dot(front, pnHat), dot(back, pnHat));
    float2 t = float2(dot(front, pnTangent), dot(back, pnTangent));
    float2 sinTheta = t * rsqrt(max(c * c + t * t, 1e-12));
    return c <= 0.0 ? saturate(horizonSide) : saturate(0.5 * (1.0 + sinTheta));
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

        VBAOMask bitmask = (VBAOMask)0;

        // Visit + and - consecutively. A single loop avoids copying the mask
        // across nested loop boundaries on ps_3_0.
        [loop] for (int tap = 0; tap < 2 * steps; ++tap)
        {
            float stepIndex = floor(0.5 * (float)tap);
            float horizonSide = 1.0 - 4.0 * frac(0.5 * (float)tap);
            float sr = (stepIndex + 0.5 + 0.5 * stepJitter) * invSteps;
            float2 offset = direction * uvRadius * (sr * sr);
            [branch] if (any(abs(offset) > 0.51 * ImageAndClip.xy))
            {
                float4 q = AOSample(uv + horizonSide * offset);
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

                            float2 u = VBAOCosineSectorU(delta, deltaBack, pnHat, pnTangent, horizonSide);
                            VBAOUpdateSectors(bitmask, lerp(u.y, u.x, weight), u.y);
                        }
                    }
                }
            }
        }

        float occluded = VBAOCount(bitmask) * (1.0 / (float)VBAO_SECTOR_COUNT);
        obscurance += projectedLength * occluded;
        openWeight += projectedLength;
    }

    return saturate(1.0 - Lighting.z * obscurance / max(openWeight, 0.00001));
}

float4 VBAOOnly(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 0)); }
float4 VBAOOnlyMedium(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 1)); }
float4 VBAOOnlyLow(float2 uv : TEXCOORD0) : COLOR0 { return float4(0, 0, 0, VBAOQuality(uv, 2)); }
float4 VBAOContactBloom(float2 uv : TEXCOORD0) : COLOR0 { return float4(ContactBloomRgb(uv), VBAOQuality(uv, 0)); }
float4 VBAOContactBloomMedium(float2 uv : TEXCOORD0) : COLOR0 { return float4(ContactBloomRgb(uv), VBAOQuality(uv, 1)); }
float4 VBAOContactBloomLow(float2 uv : TEXCOORD0) : COLOR0 { return float4(ContactBloomRgb(uv), VBAOQuality(uv, 2)); }
