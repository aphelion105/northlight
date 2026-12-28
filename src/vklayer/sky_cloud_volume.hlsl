[[vk::binding(1, 0)]] sampler2D Depth;
[[vk::binding(2, 0)]] sampler3D tCloudShape;
[[vk::binding(3, 0)]] sampler2D WaterCoverage;
[[vk::binding(4, 0)]] sampler2D EffectCoverage;
[[vk::binding(5, 0)]] sampler3D tCloudDetail;

[[vk::binding(16, 0)]] cbuffer Regs {
    float4 Projection : packoffset(c1);
    row_major float4x4 InverseView : packoffset(c3);
    float4 cCamera : packoffset(c160);
    float4 cClouds : packoffset(c161);
    float4 cWind : packoffset(c162);
    float4 cCloudTint : packoffset(c163);
    float4 cCloudShape : packoffset(c164);
    float4 LightDirection : packoffset(c165);
    float4 CloudLit : packoffset(c166);
    float4 CloudShade : packoffset(c167);
    float4 CloudSun : packoffset(c168);
};

#include "native_cloud_density.hlsli"

static const int kSteps = 16;
static const float kExtinction = 45;
static const float kGround = 6360, kBase = 1.6, kTop = 3.6;

struct CloudSpan { float origin, b, start, end; };

// Where a ray from the camera runs through the cloud layer, in km.
CloudSpan SpanOf(float3 ray)
{
    CloudSpan span;
    span.origin = kGround + cCamera.z;
    span.b = span.origin * ray.z;
    float nearD = (kGround + kBase - span.origin) * (kGround + kBase + span.origin);
    float farD = (kGround + kTop - span.origin) * (kGround + kTop + span.origin);
    span.start = nearD > 0 ? nearD / (sqrt(span.b * span.b + nearD) + span.b) : 0;
    span.end = min(cCloudTint.w, farD > 0 ? farD / (sqrt(span.b * span.b + farD) + span.b) : 0);
    return span;
}

// The share of light a step absorbs. h: its height in the layer.
float Absorption(CloudSpan span, float3 ray, int i, out float h)
{
    float ds = (span.end - span.start) / kSteps;
    float lodShape = clamp(log2(ds / (12.0 / 64.0)), 0, 5);
    float lodDetail = clamp(log2(ds / (1.6 / 32.0)), 0, 4);
    float distance = span.start + (i + 0.5) * ds;
    float rise = 2 * span.b * distance + distance * distance;
    float altitude = cCamera.z + rise / (sqrt(span.origin * span.origin + rise) + span.origin);
    h = (altitude - kBase) / (kTop - kBase);
    float3 position = float3(cCamera.xy + distance * ray.xy, altitude);
    return 1 - exp(-Density(position, h, lodShape, lodDetail, true) * ds * kExtinction);
}

// The share of the sun or moon that the clouds in front of it let through.
float4 LayerSkyCloudLight(float2 uv)
{
    float3 ray = LightDirection.xyz;
    CloudSpan span = SpanOf(ray);
    float transmit = 1;
    [loop] for (int i = 0; i < kSteps && span.end > span.start; ++i)
    {
        float h;
        transmit *= 1 - Absorption(span, ray, i, h);
    }
    return lerp(1, transmit, smoothstep(0.02, 0.09, ray.z));
}

float4 LayerSkyCloudVolume(float2 uv)
{
    if (tex2D(Depth, uv).r < 1 || tex2D(WaterCoverage, uv).r > 0 || any(tex2D(EffectCoverage, uv) > 0)) discard;
    float3 view = float3(((uv * float2(2, -2) + float2(-1, 1)) / Projection.xy), Projection.z);
    float3 ray = normalize(mul(float4(view, 0), InverseView).xyz);
    if (ray.z <= 0.02) discard;

    CloudSpan span = SpanOf(ray);
    if (span.end <= span.start) discard;

    // This post-world pass has a fixed step budget. Native owns its amortized panorama and scattering LUT.
    float transmit = 1;
    float light = 0;
    [loop] for (int i = 0; i < kSteps; ++i)
    {
        float h;
        float absorption = Absorption(span, ray, i, h);
        light += transmit * absorption * lerp(0.35, 0.95, saturate(h + 0.25 * dot(ray, LightDirection.xyz)));
        transmit *= 1 - absorption;
        if (transmit < 0.01) break;
    }
    float alpha = (1 - transmit) * smoothstep(0.02, 0.09, ray.z);
    float3 colour = cCloudTint.rgb * (light / max(1 - transmit, 0.001));
    const float3 luma = float3(0.2126, 0.7152, 0.0722);
    float brightness = dot(colour, luma);
    float3 authored = CloudLit.rgb * 0.5 + CloudShade.rgb + CloudSun.rgb * saturate(brightness);
    float authoredLuma = dot(authored, luma);
    float3 tinted = authored * min(brightness / max(authoredLuma, 0.02), 4);
    return float4(lerp(colour, tinted, saturate(authoredLuma * 20)), alpha);
}
