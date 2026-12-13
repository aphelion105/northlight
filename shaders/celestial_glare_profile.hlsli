// Radius and support are measured in disc radii. Emission stores the
// exponential core rate, support, peak and pass selector, as in c12.
float celestialGlare(float radius, bool solar, float4 emission, float tailWeight){
    float r2=radius*radius;
    float edge=1-smoothstep(.35*emission.y,emission.y,radius);
    float3 tail=float3(exp2(-.12*r2),exp2(-.025*r2),exp2(-.008*r2));
    if(solar)return (emission.z*exp2(-emission.x*r2)+tailWeight*dot(tail,float3(.25,.35,.40)))*edge;
    return emission.z*.35*exp2(-1.11*max(radius-1,0))*edge;
}
