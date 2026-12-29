#include "../src/d3d11/d3d11_spell_fog.hlsl"
#include "../src/d3d11/d3d11_quest_markers.hlsl"

float4 SpellFogFixture(float4 position:SV_Position):SV_Target {
    clip(position.x-1);
    // Include a core well above the .5 linear threshold plus a midtone.
    return nlFogSpell(float4(position.x>=2?.9:.5,.25,.125,position.x>=3?0:.375),position);
}

MarkerVertex QuestFixtureVertex(uint id:SV_VertexID) {
    MarkerVertex vertex=(MarkerVertex)0;
    vertex.position=float4(id==1?3:-1,id==2?-3:1,.99,1);
    vertex.fog=.125;
    return vertex;
}

float4 questPreamble(MarkerVertex vertex) {
    clip(min(vertex.position.x-8,40-vertex.position.x));
    return float4(float3(.12,.06,.02)*vertex.fog.x,.6);
}

float4 QuestFixtureNative(MarkerVertex vertex):SV_Target {
    return questPreamble(vertex);
}

float4 QuestFixtureTransfer(MarkerVertex vertex):SV_Target {
    return nlFogSpell(questPreamble(vertex),vertex.position);
}
