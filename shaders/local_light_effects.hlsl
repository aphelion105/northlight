// One selected local source per pass. Subtract only its occluded contribution
// from LocalDirect, using exactly the same normals, falloff, fade and sun gain.
sampler2D LocalDepth : register(s0);
samplerCUBE LocalCube : register(s1);
sampler2D LocalResolved : register(s1); // LocalLightingSoft only.
sampler2D LocalWater : register(s2);
sampler2D LocalNormals : register(s3);
sampler2D LocalBaseline : register(s4);
sampler2D BumpMaterial : register(s5);
float4 BumpControl : register(c12);
#include "auto_bump_normal.hlsl"
// LocalLighting PS constants:
float4 LocalImage : register(c0); // inverse full width/height, near,far
float4 LocalProjection : register(c1); // signed proj X,Y,Zsign, depth viewport MinZ
float4 LocalDepthInfo : register(c2); // inverse viewport depth range, water mask ready, correction strength, world-unit bias
row_major float4x4 LocalInverseView : register(c3);
float4 LocalPosition : register(c7); // xyz source position,w inverse attenuation span
float4 LocalColor : register(c8); // rgb source color*intensity,w attenuation end
float4 LocalShadow : register(c9); // cube near,far,inverse resolution,PCF angular radius in texels
float4 LocalGain : register(c10); // direct gain, sunlit cut, directional shadow strength, sun energy
float4 LocalSun : register(c11); // world direction toward the sun
float4 LocalShadowOffset : register(c13); // cube origin minus current light origin
// Shadow VS constants c0..c3 are separately bound, row-major clip matrix.
row_major float4x4 LocalFaceMatrix : register(c0);
// Shadow PS uses c0: xyz unused,w alpha cutoff (<0 disables alpha test).
float4 LocalMaterial : register(c0);
// Shadow PS c1 (0.3.151): x squared attenuation end, y the face matrix's half-texel skew,
// z squared inner radius (attached lights: skip the holder's hand), w cube depth scale far/(far-near).
// Nothing beyond the light's range is stored: the correction there is exactly zero
// for every receiver, and a cached static face then depends only on in-range casters.
float4 LocalSphere : register(c1);
sampler2D LocalAlpha : register(s0);
struct LocalCaster {float4 position:POSITION0;float2 uv:TEXCOORD0;float4 clip:TEXCOORD7;};
// Clip Z loses the near-plane term when the large world-space translations
// of the view and light cancel. W already holds axial light-space distance.
// Non-perspective passes supply explicit depth and zero scale.
float localCasterZ(float4 clipPosition,float scale) {
    return scale>0?(clipPosition.w-.1)*scale:clipPosition.z;
}
LocalCaster LocalShadowVS(float3 position:POSITION0,float2 uv:TEXCOORD0) {
    LocalCaster o;
    o.position=position.x*LocalFaceMatrix[0]+position.y*LocalFaceMatrix[1]+position.z*LocalFaceMatrix[2]+LocalFaceMatrix[3];
    o.clip=o.position;o.uv=uv;
    // Match hardware depth ordering to the R32F map, including overlapping
    // lamp parts. The Z axis is the unit forward axis times far/(far-near).
    float3 forward=float3(LocalFaceMatrix[0].w,LocalFaceMatrix[1].w,LocalFaceMatrix[2].w);
    float3 depthAxis=float3(LocalFaceMatrix[0].z,LocalFaceMatrix[1].z,LocalFaceMatrix[2].z);
    o.position.z=localCasterZ(o.clip,dot(forward,depthAxis));
    return o;
}
// Opaque six-op single-influence replays share a bounded palette across instances.
// Original per-vertex bone indices and DP4 order are preserved; no CPU deformation.
float4 PaletteProjection[4] : register(c0);
float4 CasterPalette[248] : register(c4);
float4 CasterPaletteInfo : register(c252); // 3 * the source mesh's first used bone
LocalCaster LocalPaletteShadowVS(float3 position:POSITION0,float4 bone:BLENDINDICES0,float first:TEXCOORD1) {
    int at=(int)(3*bone.x+first-CasterPaletteInfo.x);float4 source=float4(position,1);
    float4 view=float4(dot(CasterPalette[at],source),dot(CasterPalette[at+1],source),dot(CasterPalette[at+2],source),1);
    LocalCaster o;o.position=float4(dot(PaletteProjection[0],view),dot(PaletteProjection[1],view),dot(PaletteProjection[2],view),dot(PaletteProjection[3],view));
    o.clip=o.position;o.uv=0;return o;
}
struct LocalShadowOutput {float4 native:COLOR0;float4 depth:COLOR1;};
LocalShadowOutput LocalShadowPS(float2 uv:TEXCOORD0,float4 clipPosition:TEXCOORD7,float4 diffuse:COLOR0) {
    // Rebuild after interpolation for both static and patched game vertices.
    float z=localCasterZ(clipPosition,LocalSphere.w);
    LocalShadowOutput output;output.depth=saturate(z/clipPosition.w);output.native=output.depth.xxxx;
    // Light-space offset from the face clip position (faceMatrix: right=x+h*w, up=y-h*w, forward=w).
    float3 offset=float3(clipPosition.x+LocalSphere.y*clipPosition.w,clipPosition.y-LocalSphere.y*clipPosition.w,clipPosition.w);
    float squared=dot(offset,offset);clip(LocalSphere.x-squared);clip(squared-LocalSphere.z);
    [branch]if(LocalMaterial.w>=0){
        float alpha=LocalMaterial.x==2?diffuse.a:tex2D(LocalAlpha,uv).a;
        if(LocalMaterial.x==1||LocalMaterial.x==3)alpha*=diffuse.a;
        if(LocalMaterial.y>.5){output.native.a=alpha;return output;}
        if(LocalMaterial.x==3){
            // UV-anchored 4x4 Bayer coverage: native distance fade survives
            // shadow-map/camera movement; zero alpha never casts a rectangle.
            float2 cell=floor(uv*64),bit0=frac(cell*.5)*2,bit1=frac(floor(cell*.5)*.5)*2;
            float rank=frac((bit0.x*2+bit0.y*3)*.25)*16+frac((bit1.x*2+bit1.y*3)*.25)*4;
            clip(alpha-(rank+.5)/16);
        }else clip(alpha-LocalMaterial.w);
    }
    return output;
}
float2 localDepthUV(float2 uv) {
    float2 dims=floor(1/LocalImage.xy+.5);
    return (clamp(floor(uv*dims),0,dims-1)+.5)*LocalImage.xy;
}
float localDepth(float2 uv){return saturate((tex2Dlod(LocalDepth,float4(uv,0,0)).r-LocalProjection.w)*LocalDepthInfo.x);}
float localDistance(float d){return LocalImage.z*LocalImage.w/max(LocalImage.w-d*(LocalImage.w-LocalImage.z),.00001);}
float3 localView(float2 uv,float d) {
    float2 xy=((uv-.5*LocalImage.xy)*float2(2,-2)+float2(-1,1))/LocalProjection.xy;
    return float3(xy,LocalProjection.z)*localDistance(d);
}
float3 localWorld(float3 v){return v.x*LocalInverseView[0].xyz+v.y*LocalInverseView[1].xyz+v.z*LocalInverseView[2].xyz+LocalInverseView[3].xyz;}
float3 localNormal(float2 uv,float3 p) {
    float2 lo=.5*LocalImage.xy,hi=1-lo;
    float2 l=max(uv-float2(LocalImage.x,0),lo),r=min(uv+float2(LocalImage.x,0),hi);
    float2 u=max(uv-float2(0,LocalImage.y),lo),b=min(uv+float2(0,LocalImage.y),hi);
    float3 pl=localView(l,localDepth(l)),pr=localView(r,localDepth(r));
    float3 pu=localView(u,localDepth(u)),pb=localView(b,localDepth(b));
    float3 tx=(uv.x<=lo.x||dot(pr-p,pr-p)<dot(p-pl,p-pl))&&uv.x<hi.x?pr-p:p-pl;
    float3 ty=(uv.y<=lo.y||dot(pb-p,pb-p)<dot(p-pu,p-pu))&&uv.y<hi.y?pb-p:p-pu;
    float3 n=cross(tx,ty);n*=rsqrt(max(dot(n,n),1e-12));n=dot(n,-p)<0?-n:n;
    return n.x*LocalInverseView[0].xyz+n.y*LocalInverseView[1].xyz+n.z*LocalInverseView[2].xyz;
}
float3 localCubeTexelRay(float3 ray) {
    float3 a=abs(ray);float major=max(a.x,max(a.y,a.z));float3 direction=ray/major;
    // POINT cube lookup returns the nearest texel's depth, not the depth on
    // the original continuous ray. Use that texel's centre for both the lookup
    // and the receiver plane, including at face boundaries.
    float3 center=(floor((direction+1)*(.5/LocalShadow.z))+.5)*(2*LocalShadow.z)-1;
    center=clamp(center,-1+LocalShadow.z,1-LocalShadow.z);
    return (a.x>=a.y&&a.x>=a.z)?float3(direction.x,center.yz):
        (a.y>=a.z?float3(center.x,direction.y,center.z):float3(center.xy,direction.z));
}
// Interpolate depth comparisons, never depths. Four equally weighted POINT
// samples quantized contact shadows into quarter-visibility steps on walls.
float localCubePcf(float3 position,float3 depthPlane,float depthA) {
    float3 major=abs(position);bool faceX=major.x>=major.y&&major.x>=major.z;bool faceY=!faceX&&major.y>=major.z;
    float3 face=position/max(major.x,max(major.y,major.z));
    float2 uv=faceX?face.yz:faceY?face.xz:face.xy;
    float2 texel=(uv+1)*(.5/LocalShadow.z)-.5;
    float2 blend=frac(texel),base=(floor(texel)+.5)*(2*LocalShadow.z)-1;
    // Across an edge, sample the neighbouring face's border texel. At a cube
    // corner the fourth footprint corner is shared by the three real faces.
    float2 outsideWeight=max(0,(abs(uv)-(1-LocalShadow.z))*(.5/LocalShadow.z));
    float cornerShare=outsideWeight.x*outsideWeight.y/3;
    float visibility=0,lit=0;
    [loop]for(int i=0;i<4;++i){
        float2 offset=float2((i==1||i==3)?1:0,i>=2?1:0);
        float2 center=base+offset*(2*LocalShadow.z);
        float3 ray=faceX?float3(face.x,center):faceY?float3(center.x,face.y,center.y):float3(center,face.z);
        float3 magnitude=abs(ray),clamped=clamp(ray,-1+LocalShadow.z,1-LocalShadow.z);
        ray=(magnitude.x>=magnitude.y&&magnitude.x>=magnitude.z)?float3(ray.x<0?-1:1,clamped.yz):
            (magnitude.y>=magnitude.z?float3(clamped.x,ray.y<0?-1:1,clamped.z):float3(clamped.xy,ray.z<0?-1:1));
        float deltaDepth=dot(depthPlane,ray);
        float stored=texCUBElod(LocalCube,float4(ray,0)).r;
        float compare=(deltaDepth<=0||saturate(depthA-deltaDepth)<=stored+.000002)?1:0;
        float2 weight=lerp(1-blend,blend,offset);
        visibility+=compare*(min(abs(center.x),abs(center.y))>1?0:weight.x*weight.y+cornerShare);lit+=compare;
    }
    return lit==4?1:visibility;
}
float localVisibilityInRange(float3 delta,float3 normal,float distance,bool soft) {
    // Task 43: dot(normal,delta)>=0 is a face turned from the lamp (facing 0, estimate 0): the correction is 0 whatever
    // the visibility, so the 4-tap cube PCF is skipped.
    if(dot(normal,delta)>=0)return 1;
    float3 direction=delta/max(distance,.00001);
    // World-unit normal bias remains independent of cube near/far precision.
    float grazing=1-abs(dot(normal,direction));
    float3 biased=delta+normal*LocalDepthInfo.w*(1+grazing*2);
    float3 axis=abs(direction.z)<.9?float3(0,0,1):float3(0,1,0);
    float3 tangent=normalize(cross(direction,axis)),bitangent=cross(direction,tangent);
    float plane=dot(normal,biased);
    if(plane>=-.0001)return 1; // The normal offset has passed the light's plane.
    float depthA=LocalShadow.y/(LocalShadow.y-LocalShadow.x);
    float3 depthPlane=normal*(depthA*LocalShadow.x/plane);
    float angular=2*LocalShadow.z*LocalShadow.w;
    if(!soft)return localCubePcf(biased,depthPlane,depthA);
    float extra=0;
    if(soft){
    // A bounded .08-world-unit emitter. Attenuation range is not emitter size.
    // Reconstruct each face's axial depth before measuring its ray distance.
    float cone=0,blockers=0;
    [loop]for(int y=0;y<4;++y){
        float3 row=bitangent*((y-1.5)/3);
        [loop]for(int x=0;x<4;++x){
        float offset=(x-1.5)/3;
        float3 ray=localCubeTexelRay(biased+distance*angular*4*(tangent*offset+row));
        float deltaDepth=dot(depthPlane,ray);
        float stored=texCUBElod(LocalCube,float4(ray,0)).r;
        if(deltaDepth>0&&stored<min(depthA-deltaDepth-.000002,.999999)){
            float rayLength=length(ray),receiverDistance=depthA*LocalShadow.x*rayLength/deltaDepth;
            float blockerDistance=depthA*LocalShadow.x*rayLength/max(depthA-stored,1e-6);
            cone+=.08*max(receiverDistance-blockerDistance,0)/max(blockerDistance*receiverDistance,.0001);++blockers;
        }
    }
    }
    // A sparse blocker miss retains the base PCF, including thin casters.
    float radius=clamp(2*cone/max(blockers,1),angular,angular*4);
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
        visibility+=localCubePcf(biased+distance*extra*(tangent*offset+row),depthPlane,depthA);
    }
    }
    return visibility/(rows*rows);
}
float localVisibilityFiltered(float3 delta,float3 normal,bool soft){
    float distance=length(delta);if(distance<=LocalShadow.x||distance>=LocalShadow.y)return 1;
    return localVisibilityInRange(delta,normal,distance,soft);
}
float4 LocalShadowResolve(float2 uv:TEXCOORD0):COLOR0 {
    float2 screen=uv;uv=localDepthUV(uv);float depth=localDepth(uv);
    if(depth>=.99999)return 1;
    if(LocalDepthInfo.y>.5){float2 w=tex2Dlod(LocalWater,float4(uv,0,0)).rg;
        if(w.x>LocalImage.z&&w.x<=localDistance(depth)+max(.012,w.x*.0007)&&w.y>.003)return 1;}
    float3 p=localWorld(localView(uv,depth));
    float3 normal=tex2Dlod(LocalNormals,float4(screen,0,0)).xyz;
    float v=localVisibilityFiltered(p-LocalPosition.xyz,normal,true);
    return float4(v,v,v,1);
}
// 0: PCF; 1: legacy resolved capture; 2: fused PCSS.
float4 localLightingValue(float2 uv,int filter,bool glint=false) {
    float2 screen=uv;
    uv=localDepthUV(uv);float depth=localDepth(uv);
    if(depth>=.99999)return 0;
    if(LocalDepthInfo.y>.5){float2 w=tex2Dlod(LocalWater,float4(uv,0,0)).rg;
        if(w.x>LocalImage.z&&w.x<=localDistance(depth)+max(.012,w.x*.0007)&&w.y>.003)return 0;}
    float3 v=localView(uv,depth),p=localWorld(v);
    float3 delta=p-LocalPosition.xyz;
    float distance=length(delta);if(distance>=LocalColor.w||distance<=(filter==1?.0001:LocalShadow.x))return 0;
    // Rejected receivers need neither material decoding nor lamp shading inputs.
    float3 n=tex2Dlod(LocalNormals,float4(screen,0,0)).xyz;
    float3 geometricNormal=n;n=autoBumpNormal(uv,p,n,localDistance(depth),LocalInverseView[0].xyz,LocalInverseView[1].xyz,LocalInverseView[2].xyz);
    [branch]if(dot(n,-delta)<=0)return 0;
    float sunlit=saturate((tex2Dlod(LocalBaseline,float4(screen,0,0)).a-(1-LocalGain.z))/max(LocalGain.z,.001));
    float inv=rsqrt(max(dot(delta,delta),.0025));
    float facing=saturate(dot(n,-delta)*inv);
    float atten=saturate((LocalColor.w-1/inv)*LocalPosition.w);
    float3 contribution=LocalColor.rgb*(atten*atten*facing*LocalGain.x*(1-LocalGain.y*sunlit));
    float energy=max(contribution.r,max(contribution.g,contribution.b));
    // LocalDirect already applies the same daytime dimming. Occlusion removes
    // that contribution even when sunlight is stronger than this lamp.
    float relevance=smoothstep(.002,.01,energy);
    if(relevance<=0)return 0;
    float visibility;
    if(filter==1)visibility=tex2Dlod(LocalResolved,float4(screen,0,0)).r;
    else {
        float3 ray=delta-LocalShadowOffset.xyz;
        visibility=localVisibilityInRange(ray,geometricNormal,length(ray),filter==2);
    }
    float occlusion=1-visibility;
    float3 corrected=-contribution*(occlusion*relevance*LocalDepthInfo.z);
    if(glint){
        const float response=materialLampResponse(uv,localDistance(depth),normalize(LocalInverseView[3].xyz-p),n,-delta*inv);
        const float visible=1-occlusion*saturate(LocalDepthInfo.z);
        corrected+=LocalColor.rgb*(atten*atten*LocalGain.x*(1-LocalGain.y*sunlit)*response*visible*LocalShadowOffset.w);
    }
    return float4(corrected,0);
}
float4 LocalLighting(float2 uv:TEXCOORD0):COLOR0{return localLightingValue(uv,0);}
// Retained for replaying captures from the former two-pass point pipeline.
float4 LocalLightingSoft(float2 uv:TEXCOORD0):COLOR0{return localLightingValue(uv,1);}
float4 LocalLightingPcss(float2 uv:TEXCOORD0):COLOR0{return localLightingValue(uv,2);}
float4 LocalLightingGlint(float2 uv:TEXCOORD0):COLOR0{return localLightingValue(uv,0,true);}
float4 LocalLightingGlintPcss(float2 uv:TEXCOORD0):COLOR0{return localLightingValue(uv,2,true);}

// Native material endpoints are evaluated by the original VS/PS programs.
// Mixing their results preserves authored saturation, fog and every other
// light. No FGL radiance or inferred albedo is subtracted from the base scene.
samplerCUBE NativeCubeB : register(s2);
float4 NativePositionB : register(c10);
float4 NativeShadowB : register(c11);
samplerCUBE NativeCubeC : register(s3);
float4 NativePositionC : register(c12);
float4 NativeShadowC : register(c13);
float nativeLocalVisibility(float3 delta,float3 normal,float farZ,int source,int count) {
    float distance=length(delta);
    if(distance<=LocalShadow.x||distance>=farZ)return 1;
    normal=dot(normal,delta)>0?-normal:normal;
    float3 direction=delta/max(distance,.00001);
    float grazing=1-abs(dot(normal,direction));
    float3 biased=delta+normal*LocalDepthInfo.w*(1+grazing*2);
    float plane=dot(normal,biased);
    if(plane>=-.0001){biased=delta;plane=dot(normal,delta);}
    float depthA=farZ/(farZ-LocalShadow.x);
    float3 depthPlane=plane<0?normal*(depthA*LocalShadow.x/plane):0;
    float3 radial=abs(delta)*(max(distance-LocalDepthInfo.w,LocalShadow.x)/distance);
    float3 major=abs(biased);bool faceX=major.x>=major.y&&major.x>=major.z;bool faceY=!faceX&&major.y>=major.z;
    float3 face=biased/max(major.x,max(major.y,major.z));
    float2 uv=faceX?face.yz:faceY?face.xz:face.xy;
    float2 texel=(uv+1)*(.5/LocalShadow.z)-.5;
    float2 blend=frac(texel),base=(floor(texel)+.5)*(2*LocalShadow.z)-1;
    float2 outsideWeight=max(0,(abs(uv)-(1-LocalShadow.z))*(.5/LocalShadow.z));
    float cornerShare=outsideWeight.x*outsideWeight.y/3;
    float visibility=0,lit=0;
    [loop]for(int i=0;i<4;++i){
        float2 offset=float2((i==1||i==3)?1:0,i>=2?1:0);
        float2 center=base+offset*(2*LocalShadow.z);
        float3 ray=faceX?float3(face.x,center):faceY?float3(center.x,face.y,center.y):float3(center,face.z);
        float3 magnitude=abs(ray),clamped=clamp(ray,-1+LocalShadow.z,1-LocalShadow.z);
        ray=(magnitude.x>=magnitude.y&&magnitude.x>=magnitude.z)?float3(ray.x<0?-1:1,clamped.yz):
            (magnitude.y>=magnitude.z?float3(clamped.x,ray.y<0?-1:1,clamped.z):float3(clamped.xy,ray.z<0?-1:1));
        float deltaDepth=dot(depthPlane,ray);
        float stored;[branch]if(count==1||source==0)stored=texCUBElod(LocalCube,float4(ray,0)).r;
        else { [branch]if(count>2&&source==2)stored=texCUBElod(NativeCubeC,float4(ray,0)).r;else stored=texCUBElod(NativeCubeB,float4(ray,0)).r; }
        float radialMajor=(magnitude.x>=magnitude.y&&magnitude.x>=magnitude.z)?radial.x:(magnitude.y>=magnitude.z?radial.y:radial.z);
        float expected=(deltaDepth>0&&deltaDepth<depthA)?depthA-deltaDepth:depthA-depthA*LocalShadow.x/max(radialMajor,LocalShadow.x);
        float compare=saturate(expected)<=stored+.000002?1:0;
        float2 weight=lerp(1-blend,blend,offset);
        float sampleWeight=min(abs(center.x),abs(center.y))>1?0:weight.x*weight.y+cornerShare;
        visibility+=compare*sampleWeight;lit+=compare;
    }
    return lit==4?1:visibility;

}
void nativeLocalReceiver(float3 view,out float3 position,out float3 normal) {
    position=localWorld(view);
    float3 n=cross(ddx(view),ddy(view));n*=rsqrt(max(dot(n,n),1e-30));n=dot(n,-view)<0?-n:n;
    normal=n.x*LocalInverseView[0].xyz+n.y*LocalInverseView[1].xyz+n.z*LocalInverseView[2].xyz;
}
float3 nativeLocalVisibilities(float3 view,int count){
    float3 p,n;nativeLocalReceiver(view,p,n);float3 values=1;
    [loop]for(int source=0;source<count;++source){
        float4 position=LocalPosition,shadow=LocalShadow;
        [branch]if(count>1&&source==1){position=NativePositionB;shadow=NativeShadowB;}
        [branch]if(count>2&&source==2){position=NativePositionC;shadow=NativeShadowC;}
        float value=lerp(1,nativeLocalVisibility(p-position.xyz,n,shadow.y,source,count),shadow.w);
        if(source==0)values.x=value;else if(source==1)values.y=value;else values.z=value;
    }
    return values;
}
float4 NativeLocalLighting1(float4 original:TEXCOORD0,float4 withoutA:TEXCOORD1,float3 view:TEXCOORD4):COLOR0 {
    float3 p,n;nativeLocalReceiver(view,p,n);float visibility=lerp(1,nativeLocalVisibility(p-LocalPosition.xyz,n,LocalShadow.y,0,1),LocalShadow.w);
    if(visibility==1)return original;
    if(visibility==0)return float4(withoutA.rgb,original.a);
    return float4(lerp(withoutA.rgb,original.rgb,visibility),original.a);
}
float4 NativeLocalLighting2(float4 original:TEXCOORD0,float4 withoutA:TEXCOORD1,float4 withoutB:TEXCOORD2,float4 withoutAB:TEXCOORD3,float3 view:TEXCOORD4):COLOR0 {
    float3 visibility=nativeLocalVisibilities(view,2);float a=visibility.x,b=visibility.y;
    if(min(a,b)==1)return original;
    return float4(lerp(lerp(withoutAB.rgb,withoutB.rgb,a),lerp(withoutA.rgb,original.rgb,a),b),original.a);
}

float4 NativeLocalLighting3(float4 original:COLOR0,float4 a0:TEXCOORD0,float4 b0:TEXCOORD1,float4 ab0:TEXCOORD2,float4 c0:TEXCOORD3,float4 ac0:TEXCOORD4,float4 bc0:TEXCOORD5,float4 abc0:TEXCOORD6,float3 view:TEXCOORD7):COLOR0 {
 float3 visibility=nativeLocalVisibilities(view,3);float a=visibility.x,b=visibility.y,c=visibility.z;
 if(min(min(a,b),c)==1)return original;
 float3 withC=lerp(lerp(ab0.rgb,b0.rgb,a),lerp(a0.rgb,original.rgb,a),b);
 float3 withoutC=lerp(lerp(abc0.rgb,bc0.rgb,a),lerp(ac0.rgb,c0.rgb,a),b);
 return float4(lerp(withoutC,withC,c),original.a);
}
