// Solar emission must retain HDR headroom through daytime -2 EV adaptation
// and atmospheric transmission; the lunar scale and SDR appearance stay fixed.
static const float SunHdrScale=32;
// Preserve texture contrast while giving the lunar surface headroom for bloom.
static const float MoonHdrScale=8;
float3 celestialSurfaceRadiance(float3 linearTexel,float emission,float3 linearTint,bool moon){
    return linearTexel*emission*linearTint*(moon?MoonHdrScale:SunHdrScale);
}

// Same source test for the native billboard and the projected disc. Use raw
// depth because distant silhouettes can lie past the world viewport's MaxZ.
static const int SolarSamples=16;
float solarTapVisibility(float2 uv,float rawDepth){
    return all(uv>=0)&&all(uv<1)&&rawDepth>=1.0-1.0/16777216.0?1:0;
}
float solarVisibility(float visible){
    return visible*(1.0/SolarSamples);
}

// Radius and support are measured in disc radii. Emission stores the
// exponential core rate, support, peak and pass selector, as in c12.
float celestialGlare(float radius, bool solar, float4 emission, float tailWeight){
    float r2=radius*radius;
    float edge=1-smoothstep(.35*emission.y,emission.y,radius);
    float3 tail=float3(exp2(-.12*r2),exp2(-.025*r2),exp2(-.008*r2));
    if(solar)return (emission.z*exp2(-emission.x*r2)+tailWeight*dot(tail,float3(.25,.35,.40)))*edge;
    return emission.z*.35*exp2(-1.11*max(radius-1,0))*edge;
}
