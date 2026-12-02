cbuffer NorthlightSpellMedium:register(b13) {
    float4 spellScatter; // Ambient source colour, native blend class
    float4 spellTau0;
    float4 spellTau1;
    float4 spellBankTau0;
    float4 spellBankTau1;
    float4 spellBankScatter;
};

float2 spellExtinction(float depth) {
    const float distance[7]={0,6,12,24,48,80,128};
    const float2 tau[7]={float2(0,0),float2(spellTau0.x,spellBankTau0.x),float2(spellTau0.y,spellBankTau0.y),
        float2(spellTau0.z,spellBankTau0.z),float2(spellTau0.w,spellBankTau0.w),
        float2(spellTau1.x,spellBankTau1.x),float2(spellTau1.y,spellBankTau1.y)};
    float2 extinction=tau[6];
    [unroll] for (int i=5;i>=0;--i) {
        if (depth<=distance[i+1])
            extinction=lerp(tau[i],tau[i+1],saturate((depth-distance[i])/(distance[i+1]-distance[i])));
    }
    return extinction;
}

float4 nlFogSpell(float4 color,float4 position) {
    if (spellScatter.w<0) {
        if (spellScatter.w==-2) {
            color.rgb=saturate(color.rgb);
            color.rgb=.70*color.rgb/(color.rgb+.018);
        } else if (spellScatter.w==-3) color.rgb*=4;
        else if (spellScatter.w<=-4) {
            if (spellScatter.w==-5) clip(color.a-.001);
            return float4(0,0,0,-1);
        }
        return color;
    }
    const float depth=rcp(max(spellTau1.z+position.z*spellTau1.w,1e-6));
    const float2 extinction=spellExtinction(depth);
    if (extinction.x<1e-5) return color;
    const float visibility=exp(-extinction.x);
    if (spellScatter.w>=3) {
        color.rgb=lerp(spellScatter.w==3?1:.5,color.rgb,visibility);
        return color;
    }
    const float3 rgb=max(color.rgb,0);
    const float3 radiance=lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
    const float bankVisibility=exp(-extinction.y);
    const float3 scatter=spellScatter.rgb*(bankVisibility-visibility)+spellBankScatter.rgb*(1-bankVisibility);
    const float3 fogged=max(radiance*visibility+(spellScatter.w==2?scatter:0),0);
    color.rgb=lerp(fogged*12.92,1.055*pow(fogged,1/2.4)-.055,step(.0031308,fogged));
    return color;
}
