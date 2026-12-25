// Keep native foreground pixels and multisample edges intact. The shared
// shader supplies the terrain test, wet material, reflections and rain rings.
#define main ShadeGround
#include "puddle_ps.hlsl"
#undef main

sampler2D sActorMask : register(s12);
sampler2D sLiquidMask : register(s13);
sampler2D sEffectsMask : register(s14);
sampler2D sRainMask : register(s15);
float4 cPuddleMasks : register(c91); // actor, liquid, effects (1 red, 2 emission), rain

float4 main(float2 pixel : VPOS) : COLOR0
{
    float4 uv = float4((floor(pixel) + .5) * cTexelGrid.xy, 0, 0);
    float4 effects = tex2Dlod(sEffectsMask, uv);
    float coverage = cPuddleMasks.z > 1.5 ? max(max(effects.r, effects.g), max(effects.b, effects.a)) : effects.r;
    if ((cPuddleMasks.x && tex2Dlod(sActorMask, uv).r > 0) ||
        (cPuddleMasks.y && tex2Dlod(sLiquidMask, uv).r > 0) ||
        (cPuddleMasks.z && coverage > 0) ||
        (cPuddleMasks.w && tex2Dlod(sRainMask, uv).r > 0))
        discard;
    float4 color = ShadeGround(pixel);
    // Do not write a resolved colour back over an unchanged MSAA pixel.
    if (all(color.rgb == tex2Dlod(sSceneBefore, uv).rgb)) discard;
    return color;
}
