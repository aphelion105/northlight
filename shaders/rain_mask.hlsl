// 0.3.202 (rain mask MRT): ps_2_0, the two rain-mask passes (renderer.cpp). Their own source: effects.hlsl holds ps_3_0-only code
// ([branch], loop-sized arrays) that a ps_2_0 compile of the whole file rejects.
sampler2D Scene : register(s0);
sampler2D Depth : register(s1);
sampler2D RainColor : register(s2);
sampler2D Foreground : register(s3);
sampler2D RainWater : register(s4);
float4 ForegroundInfo : register(c0);

// RainMaskMRT replaces the game's fixed-function stage 0 (MODULATE texture x diffuse, colour and alpha) for a rain draw and writes white with
// the streak alpha to render target 1 as well: RT1 is colour-masked to red, so the draw's own SRCALPHA/INVSRCALPHA blend lays the streaks'
// coverage over each other in red (RT0's colour and alpha blend as without the mask).
float4 RainMaskMRT(float4 diffuse : COLOR0, float2 uv : TEXCOORD0, out float4 mask : COLOR1) : COLOR0
{
    float4 c = tex2D(Scene, uv) * diffuse;
    mask = float4(1, 1, 1, c.a);
    return c;
}

float4 RainColorMRT(float4 diffuse : COLOR0, float2 uv : TEXCOORD0,
                    out float4 mask : COLOR1, out float4 rain : COLOR2) : COLOR0
{
    float4 c = tex2D(Scene, uv) * diffuse;
    mask = float4(1, 1, 1, c.a);
    rain = c;
    return c;
}

// RainScrub: Scene = the final scene depth, Depth = the depth snapshot taken before the frame's first rain draw. Pixels whose depth did not
// change are discarded (the mask stays); a pixel something was drawn over since gets 0 (the pass writes red only).
float4 RainScrub(float2 uv : TEXCOORD0) : COLOR0
{
    clip(abs(tex2D(Scene, uv).r - tex2D(Depth, uv).r) - 1e-6);
    return 0;
}

float3 rainDecode(float3 color)
{
    return lerp(color / 12.92, pow(mad(color, 1.0/1.055, .055/1.055), 2.4), step(.04045, color));
}

// Reconstruct the background behind the native alpha-blended rain in the
// native blend space. The world compositor accepts the signed difference
// and combined alpha coverage alongside its ordinary foreground input.
float4 RainForeground(float2 uv : TEXCOORD0) : COLOR0
{
    float rain = tex2D(Depth, uv).r;
    float4 foreground = tex2D(Foreground, uv);
    float oldCoverage = dot(foreground.ra, ForegroundInfo.xy);
    [branch] if (rain < .001) {
        float3 oldEmission = foreground.rgb * ForegroundInfo.y;
        if (ForegroundInfo.x > .5) oldEmission = tex2D(Scene, uv).rgb * oldCoverage;
        return float4(oldEmission, oldCoverage);
    }
    float3 scene = tex2D(Scene, uv).rgb;
    float3 rainColor = tex2D(RainColor, uv).rgb;
    float transmission = 1 - rain;
    float3 background = max((scene - rainColor) / max(transmission, .003921569), 0);
    // Keep an alpha-only overlay's existing colour protection when rain
    // upgrades the foreground texture to the packed RGB/coverage format.
    float3 oldEmission = foreground.rgb * ForegroundInfo.y + background * (oldCoverage * ForegroundInfo.x);
    background = max(background - oldEmission, 0);
    // SDR computes the foreground weight in encoded space before lighting.
    if (ForegroundInfo.z < .5)
        background = scene * rainDecode(background) / max(rainDecode(scene), .000001);
    // The HDR receiver is decoded after the native, encoded-space blend.
    // On a bright background that attributes more light to each streak than
    // on a dark one. Equal alpha then subtracts the same fog light from both.
    // Approximate the decoded streak energy with a difference of squares,
    // normalized by the straight rain tint: (S^2 - (S-aT)^2) / (a T^2).
    // Only the fog weight changes. Keep the measured RGB, native occlusion,
    // and the independent coverage of any earlier foreground layer intact.
    float fogAlpha = rain;
    if (ForegroundInfo.z > .5) {
        const float3 luma = float3(.2126, .7152, .0722);
        float tint = dot(rainColor, luma) / rain;
        float energy = 2 * dot(scene, luma) / max(tint, .001) - rain;
        // Interpolate the actual fog weights, after clipping. This preserves
        // two thirds of the storm contrast above the balanced streaks on
        // both sides of the skyline, even on a bright background.
        float soft = saturate(rain * 1.72 * (energy - .49));
        float storm = min(rain, saturate(rain * 1.72 * (energy - .83)));
        float extinction = lerp(soft, storm, 2.0 / 3.0);
        float confidence = saturate((tint - .20) * 3.125) * saturate(2 * transmission);
        fogAlpha = lerp(rain, extinction, confidence);
    }
    return float4(scene - background * transmission, 1 - (1 - fogAlpha) * (1 - oldCoverage));
}

// Compact depth stores positive view distance. Tideglass additionally reads coverage from G.
float4 TideglassCoverage(float2 uv : TEXCOORD0) : COLOR0
{
    float distance = tex2D(Scene, uv).r;
    return float4(distance, distance > 0, 0, 1);
}

// Reapply the captured rain layer only to pixels covered by the replacement surface.
float4 TideglassRetainRain(float2 uv : TEXCOORD0) : COLOR0
{
    float coverage = tex2D(Depth, uv).r;
    float2 liquid = tex2D(RainWater, uv).rg;
    // EffectsMask stores 2 in G for a replaced procedural surface.
    clip(min(min(coverage, liquid.r) - .001, liquid.g * ForegroundInfo.y - 1.5 * ForegroundInfo.y));
    return float4(tex2D(Scene, uv).rgb * lerp(coverage, 1, ForegroundInfo.x), coverage);
}

// Restore only wet pixels still in front of the final opaque scene. The
// native water mask predates later depth writers (e.g. a nearby character).
void ClipHiddenLiquid(float2 uv)
{
    float distance = tex2D(RainWater, uv).r;
    float surfaceZ = ForegroundInfo.x + ForegroundInfo.y / max(distance, .001);
    clip(min(distance - .001, tex2D(Depth, uv).r - surfaceZ + 2.0e-7));
}

// Modes 3/4 use the blue coverage channel for visible water. Red already
// protects particles, text and emission. Subtract it before adding diffuse.
float4 TideglassLitForeground(float2 uv : TEXCOORD0) : COLOR0
{
    ClipHiddenLiquid(uv);
    float3 native = tex2D(Scene, uv).rgb;
    float3 coverage = tex2D(RainColor, uv).rgb;
    if (ForegroundInfo.z > 3.5) return float4(native * coverage.b, coverage.b);
    float3 layer = tex2D(Foreground, uv).rgb;
    float lit = saturate(coverage.b - coverage.r);
    return float4(layer + max(native - layer, 0) * (lit / max(1 - coverage.r, .0001)), coverage.b);
}

float4 TideglassForeground(float2 uv : TEXCOORD0) : COLOR0
{
    ClipHiddenLiquid(uv);
    float4 layer = tex2D(Foreground, uv);
    // Classic D3D9 MSAA cannot safely attach the two auxiliary targets.
    // Compare resolved native colours across the translucent draws instead.
    if (ForegroundInfo.z > .5) {
        float3 native = tex2D(Scene, uv).rgb;
        // A device with only one free MRT can retain coverage without RGB.
        if (ForegroundInfo.z > 1.5) return float4(native * layer.r, layer.r);
        float3 delta = abs(native - layer.rgb);
        clip(max(delta.r, max(delta.g, delta.b)) - .5/255.0);
        return float4(native, 1);
    }
    // Packed RGB already includes the native source blend. Additive spells
    // have nonzero RGB even when there is no alpha coverage at all.
    return layer;
}
