#include "d3d11_hud.hlsl"

// Keep the rasterized depth losslessly across the FP16 coverage target. Later
// depth owners retire hidden names even if they used a separate geometry pass.
float4 WorldNameMark(NativeHudInput glyph):SV_Target {
    float alpha=source(glyph.color,glyph.uv.xy).a;
    clip(alpha-1e-6);
    uint bits=asuint(glyph.position.z);
    return float4(bits&2047,(bits>>11)&2047,bits>>22,1);
}
Texture2D<float4> savedColor:register(t2);
Texture2DMS<float4> savedColorMS:register(t2);
Texture2D<float4> nameMask:register(t3);
Texture2DMS<float4> nameMaskMS:register(t3);
// Read native text coverage, including the client's glyph atlas selection,
// without implementing its distance field and bitmap decoding a second time.
float4 markText(float depth,float alpha) {
    clip(alpha-1e-6);
    uint bits=asuint(depth);
    return float4(bits&2047,(bits>>11)&2047,bits>>22,1);
}
float4 TextDepthMark(float4 p:SV_Position):SV_Target {
    return markText(p.z,nameMask.Load(int3(p.xy,0)).a);
}
float4 TextDepthMarkMS(float4 p:SV_Position,uint sample:SV_SampleIndex):SV_Target {
    return markText(p.z,nameMaskMS.Load(int2(p.xy),sample).a);
}
cbuffer NameDisplay:register(b3) { uint showNames; }
struct NamePixel { float4 color:SV_Target; float depth:SV_Depth; };
NamePixel restoreName(float4 original,float4 mark) {
    if (mark.a<.5) discard;
    NamePixel result;result.color=original;
    if (showNames) result.color.rgb=lerp(original.rgb,float3(1,0,1),.5);
    result.depth=asfloat(uint(mark.x)|(uint(mark.y)<<11)|(uint(mark.z)<<22));
    return result;
}
NamePixel WorldNameRestore(float4 p:SV_Position) {
    int3 at=int3(p.xy,0);return restoreName(savedColor.Load(at),nameMask.Load(at));
}
NamePixel WorldNameRestoreMS(float4 p:SV_Position,uint sample:SV_SampleIndex) {
    int2 at=int2(p.xy);return restoreName(savedColorMS.Load(at,sample),nameMaskMS.Load(at,sample));
}
