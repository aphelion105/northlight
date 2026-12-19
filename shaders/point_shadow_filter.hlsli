#include "point_shadow_taps.hlsli"

// The host supplies casterCubeDepth(ray, slots). All projections use axial
// depth and point sampling. cubeInfo holds near, far, inverse size and filter scale.
float3 localCubeTexelRay(float3 ray,float texelSize) {
    float3 a=abs(ray);float major=max(a.x,max(a.y,a.z));float3 direction=ray/major;
    // POINT cube lookup returns the nearest texel's depth, not the depth on
    // the original continuous ray. Use that texel's centre for both the lookup
    // and the receiver plane, including at face boundaries.
    float halfSide=.5/texelSize;
    float3 pixel=direction*halfSide+halfSide;
    float3 index=pointShadowClamp(float4(floor(pixel),0),1/texelSize-1).xyz;
    float3 center=mad(index,2*texelSize,texelSize-1);
    return (a.x>=major)?float3(direction.x,center.yz):
        (a.y>=a.z?float3(center.x,direction.y,center.z):float3(center.xy,direction.z));
}
// Interpolate depth comparisons, never depths. Four equally weighted POINT
// samples quantized contact shadows into quarter-visibility steps on walls.
float localCubePcf(int2 slots,float texelSize,float3 position,float3 depthPlane,float depthA) {
    float3 major=abs(position);bool faceX=major.x>=max(major.y,major.z);bool faceY=major.y>=major.z;
    float3 face=position/max(major.x,max(major.y,major.z));
    float2 uv=faceX?face.yz:faceY?face.xz:face.xy;
    // Inside this face the two texel centres already lie in [-1+1/N,1-1/N].
    // Snap the major axis once. Only taps crossing a seam need a new major axis.
    face=face<0?-1:1;
    float2 texel=(uv+1)*(.5/texelSize)-.5;
    // Leave the PCF endpoints unclamped so seam taps still change faces.
    float2 blend=frac(texel),base=mad(floor(texel),2*texelSize,texelSize-1);
    // Across an edge, sample the neighbouring face's border texel. At a cube
    // corner the fourth footprint corner is shared by the three real faces.
    float2 outsideWeight=max(0,(abs(uv)-(1-texelSize))*(.5/texelSize));
    float cornerShare=outsideWeight.x*outsideWeight.y/3;
    float2 high=base+2*texelSize;
    float4 weights=pointShadowWeights(blend,cornerShare);
    // Pair endpoint magnitudes in the same raster order as the weights.
    // Two crossings mark the missing fourth face at a cube corner. Its
    // weight is already shared, but keep the depth test for the lit count.
    float4 endpoints=float4(base,high);
    float4 ends=abs(endpoints);
    float4 crossings=max(ends.xzxz,ends.yyww);
    weights=min(ends.xzxz,ends.yyww)>1?0:weights;
    float visibility=0,lit=0;
    [loop]for(int i=0;i<4;++i){
        float weight;
        float2 center=pointShadowTap(endpoints,i,weights,weight);
        float3 ray=faceX?float3(face.x,center):faceY?float3(center.x,face.y,center.y):float3(center,face.z);
        float3 magnitude=abs(ray);
        [branch]if(crossings.x>1){
            float3 clamped=clamp(ray,-1+texelSize,1-texelSize);
            ray=(magnitude.x>=magnitude.y&&magnitude.x>=magnitude.z)?float3(ray.x<0?-1:1,clamped.yz):
                (magnitude.y>=magnitude.z?float3(clamped.x,ray.y<0?-1:1,clamped.z):float3(clamped.xy,ray.z<0?-1:1));
        }
        crossings=crossings.yzwx;
        float deltaDepth=dot(depthPlane,ray);
        float stored=casterCubeDepth(ray,slots);
        float compare=deltaDepth<=0?1:(saturate(depthA-deltaDepth)<=stored+.000002?1:0);
        visibility+=compare*weight;lit+=compare;
    }
    return lit==4?1:visibility;
}
float pointShadowVisibility(int2 slots,float4 cubeInfo,float normalBias,float3 delta,float3 normal,
                            float distance,bool soft,bool checkFacing) {
    float texelSize=cubeInfo.z;
    // The correction-only path already tested this geometric normal before bump mapping.
    if(checkFacing&&dot(normal,delta)>=0)return 1;
    float3 direction=delta/max(distance,.00001);
    // World-unit normal bias remains independent of cube near/far precision.
    float grazing=1-abs(dot(normal,direction));
    float3 biased=delta+normal*normalBias*(1+grazing*2);
    // Cross with the Z or Y unit axis without multiplying by zeros.
    bool useZ=abs(direction.z)<.9;
    float3 tangent=normalize(float3(useZ?direction.y:-direction.z,useZ?-direction.x:0,useZ?0:direction.x));
    float3 bitangent=cross(direction,tangent);
    float plane=dot(normal,biased);
    if(plane>=-.0001)return 1; // The normal offset has passed the light's plane.
    float depthA=cubeInfo.y/(cubeInfo.y-cubeInfo.x);
    float3 depthPlane=normal*(depthA*cubeInfo.x/plane);
    float angular=2*texelSize*cubeInfo.w;
    if(!soft)return localCubePcf(slots,texelSize,biased,depthPlane,depthA);
    float extra=0;
    if(soft){
    // A bounded .08-world-unit emitter. Attenuation range is not emitter size.
    // Reconstruct each face's axial depth before measuring its ray distance.
    float cone=0,blockers=0;
    // Cone contributions are nonnegative and there are at most 16 blockers.
    // Above 32 * angular even 16 blockers force the upper radius clamp.
    // Leave one angular unit of rounding slack and finish the current row.
    [loop]for(int y=0;y<4&&cone<=angular*33;++y){
        float3 row=bitangent*((y-1.5)/3);
        [loop]for(int x=0;x<4;++x){
        float offset=(x-1.5)/3;
        float3 ray=localCubeTexelRay(biased+distance*angular*4*(tangent*offset+row),texelSize);
        float stored=casterCubeDepth(ray,slots);
        // Empty texels need no receiver-plane or distance calculations.
        [branch]if(stored<.999999){
            float deltaDepth=dot(depthPlane,ray);
            [flatten]if(deltaDepth>0&&stored<depthA-deltaDepth-.000002){
                // (receiver-blocker)/(blocker*receiver) = 1/blocker - 1/receiver.
                // Both distances are at least the .1 near plane here. Their
                // common numerator is depthA * near * length(ray).
                cone+=(depthA-stored-deltaDepth)*rsqrt(dot(ray,ray))*(.08/(depthA*cubeInfo.x));
                ++blockers;
            }
        }
    }
    }
    // A sparse blocker miss retains the base PCF, including thin casters.
    // The subtraction below also enforces the lower radius bound.
    float radius=min(2*cone/(blockers==0?1:blockers),angular*4);
    extra=max(radius-angular,0);
    }
    // The base footprint already filters one texel. Expand from zero additional
    // support so PCSS converges to exactly that footprint at contact. Each of
    // the nine samples interpolates comparisons, including at cube seams.
    float visibility=0;int rows=extra>0?3:1;
    [loop]for(int fy=0;fy<rows;++fy){
        float3 row=bitangent*((fy-1)*.5);
        [loop]for(int fx=0;fx<rows;++fx){
        float offset=(fx-1)*.5;
        visibility+=localCubePcf(slots,texelSize,biased+distance*extra*(tangent*offset+row),depthPlane,depthA);
    }
    }
    return visibility/(rows*rows);
}
