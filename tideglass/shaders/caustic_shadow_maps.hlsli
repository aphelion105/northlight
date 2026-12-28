float4 cNearX : register(c58);
float4 cNearY : register(c59);
float4 cNearZ : register(c60);
float4 cFarX : register(c61);
float4 cFarY : register(c62);
float4 cFarZ : register(c63);
float4 cCausticMaps : register(c64);   // depth sign, far available, light fade, overcast

// The two passes have different fallbacks outside the cascades.
float CausticVisibility(float3 here, float outside)
{
    float4 v = float4(here, 1.0);
    float3 q = float3(dot(v, cNearX), dot(v, cNearY), dot(v, cNearZ));
    bool outer = any(abs(q.xy) > 0.99) || q.z <= 0.0 || q.z >= 1.0;
    if (outer)
        q = float3(dot(v, cFarX), dot(v, cFarY), dot(v, cFarZ));
    if ((outer && cCausticMaps.y == 0.0) || any(abs(q.xy) > 0.99) || q.z <= 0.0 || q.z >= 1.0)
        return outside;
    float4 uv = float4(q.xy * 0.5 + 0.5, 0, 0);
    float depth = outer ? tex2Dlod(sBounceFar, uv).r : tex2Dlod(sBounceNear, uv).r;
    float bias = (0.15 + 3.0 / (1024.0 * length(outer ? cFarX.xyz : cNearX.xyz))) *
                 length(outer ? cFarZ.xyz : cNearZ.xyz);
    return (depth - q.z) * cCausticMaps.x > bias ? 0.0 : 1.0;
}
