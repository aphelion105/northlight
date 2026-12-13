// Shared by the fused world composite and both Vulkan haze passes.
// Hosts supply rays in world space and keep their own coverage masks.
#ifdef NORTHLIGHT_GLSL
#define float2 vec2
#define float3 vec3
#define rsqrt inversesqrt
#define mad(a,b,c) ((a)*(b)+(c))
#define saturate(x) clamp(x,0.0,1.0)
#define HAZE_BRANCH
#else
#define HAZE_BRANCH [branch]
#endif

float horizonRange(float viewZ,bool sky,float3 shape) {
    return sky?1.0:saturate((viewZ-shape.x)*shape.y);
}
float horizonAmount(float range,float opticalDepth,float bandScale,float edge,float3 ray,float3 world) {
    // Elevation above the apparent horizon, including the drop at sea.
    float band=exp2(-max(mad(world.z,rsqrt(dot(ray,ray)),-edge),0.0)*bandScale);
    return range*range*(3.0-2.0*range)*(1.0-exp2(-opticalDepth*band));
}
float horizonSunLift(float2 direction,float2 sun) {
    // Henyey-Greenstein g=.6 in azimuth. The horizontal lobe already
    // includes sun visibility and cos(elevation) from horizon_haze.h.
    float lobeSquared=dot(sun,sun);
    float lift=0.0;
    HAZE_BRANCH if(lobeSquared>0.0){
        float inverseLobe=rsqrt(lobeSquared);
        float lobe=lobeSquared*inverseLobe;
        float azimuth=dot(direction,sun)*rsqrt(max(dot(direction,direction),1e-12))*min(inverseLobe,1e6);
        lift=min(lobe*.64*pow(1.36-1.2*azimuth,-1.5),.25);
    }
    return lift;
}
float3 horizonScatter(float3 haze,float3 tint,float lift) {
    return haze*mad(lift,tint,1.0);
}
#undef HAZE_BRANCH
#ifdef NORTHLIGHT_GLSL
#undef saturate
#undef mad
#undef rsqrt
#undef float3
#undef float2
#endif
