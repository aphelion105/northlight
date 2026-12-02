#include "../src/d3d11/d3d11_spell_fog.hlsl"

float4 SpellFogFixture(float4 position:SV_Position):SV_Target {
    clip(position.x-1);
    return nlFogSpell(float4(.75,.25,.125,.375),position);
}
