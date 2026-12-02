Texture2D<float> SolarNear : register(t32);
Texture2D<float> SolarFar : register(t33);
Texture2D<float> LunarNear : register(t34);
Texture2D<float> LunarFar : register(t35);
Texture2D<float> SolarFine : register(t36);
Texture2D<float> LunarFine : register(t37);
Texture2D<float> StepNear : register(t38);
Texture2D<float> StepFar : register(t39);
Texture2D<float> StepActors : register(t40);
Texture2D<float> StepSunNear : register(t41);
Texture2D<float> StepSunFar : register(t42);
Texture2D<float> StepSunActors : register(t43);
Texture2D<float> StepMoonNear : register(t44);
Texture2D<float> StepMoonFar : register(t45);
Texture2D<float> StepMoonActors : register(t46);

bool surfaceShadowCovers(float3 p) {
    return max(abs(p.x),abs(p.y))<=1 && p.z>0 && p.z<1;
}

// Only static depth crosses the direction step. Re-evaluate the current actor
// map at the receiver so an old silhouette cannot persist through the fade.
float shadowStep(float current,Texture2D<float> oldNear,Texture2D<float> oldFar,Texture2D<float> actors,
                 uint bank,row_major float4x4 nearMatrix,float3 direction,float3 p,float3 n) {
    float2 weights=float2(nlRegisters[bank+8].w,nlRegisters[bank+9].x);
    [branch] if (!any(weights>0)) return current;
    row_major float4x4 prevNear=float4x4(nlRegisters[bank],nlRegisters[bank+1],nlRegisters[bank+2],nlRegisters[bank+3]);
    row_major float4x4 prevFar=float4x4(nlRegisters[bank+4],nlRegisters[bank+5],nlRegisters[bank+6],nlRegisters[bank+7]);
    float facing=dot(n,nlRegisters[bank+8].xyz);
    float lift=(1-saturate(abs(facing)))*2*DepthParams.w;
    float3 q=affinePoint(p+n*(.08+lift*DepthParams.y),prevNear);
    float3 f=affinePoint(p+n*(.08+lift*DepthParams.z),prevFar);
    float blend=shadowNearBlend(q);
    float2 plane=float2(dot(n,float3(prevNear[0].x,prevNear[1].x,prevNear[2].x)),
                       -dot(n,float3(prevNear[0].y,prevNear[1].y,prevNear[2].y)))*DepthParams.y;
    plane*=2*ShadowRange.x/(facing<0?-max(abs(facing),.15):max(abs(facing),.15));
    weights*=float2((1-blend)*surfaceShadowCovers(q),blend*surfaceShadowCovers(f));
    float mixed=current*(1-weights.x-weights.y);
    [branch] if (weights.x>0) mixed+=weights.x*surfaceFilter(oldNear,q,true,DepthParams.y,plane*DepthParams.y,softShadowFilter())*shadowReceiverFacing(facing,1);
    [branch] if (weights.y>0) mixed+=weights.y*surfaceFilter(oldFar,f,false,DepthParams.z,plane*DepthParams.z,softShadowFilter())*shadowReceiverFacing(facing,1);
    [branch] if (nlRegisters[bank+9].y>0) {
        facing=dot(n,direction);
        lift=(1-saturate(abs(facing)))*2*DepthParams.w;
        q=affinePoint(p+n*(.08+lift*DepthParams.y),nearMatrix);
        plane=float2(dot(n,float3(nearMatrix[0].x,nearMatrix[1].x,nearMatrix[2].x)),
                   -dot(n,float3(nearMatrix[0].y,nearMatrix[1].y,nearMatrix[2].y)))*DepthParams.y;
        plane*=2*ShadowRange.x/(facing<0?-max(abs(facing),.15):max(abs(facing),.15));
        float actorVisibility=surfaceFilter(actors,q,true,DepthParams.y,plane*DepthParams.y,softShadowFilter());
        mixed=min(mixed,lerp(actorVisibility,1,shadowNearBlend(q)));
    }
    return mixed;
}

float mainDirectionalVisibility(float3 p,float3 n) {
    const float current=directionalShadowFiltered(p+.08*n,n,1,softShadowFilter());
    return shadowStep(current,StepNear,StepFar,StepActors,226,NearMatrix,SunDirection.xyz,p,n);
}

float surfaceShadowSource(Texture2D<float> nearMap,Texture2D<float> farMap,Texture2D<float> fineMap,row_major float4x4 nearMatrix,
                          row_major float4x4 farMatrix,float3 p,float3 n,float4 direction,float2 uv,out bool known,
                          Texture2D<float> oldNear,Texture2D<float> oldFar,Texture2D<float> actors,uint bank) {
    const float facing=dot(n,direction.xyz);
    const float lift=(1-saturate(abs(facing)))*2*DepthParams.w;
    const float3 nearP=affinePoint(p+n*(.08+lift*DepthParams.y),nearMatrix);
    const float3 farP=affinePoint(p+n*(.08+lift*DepthParams.z),farMatrix);
    known=surfaceShadowCovers(farP);
    const float blend=shadowNearBlend(nearP);
    const float2 plane=float2(dot(n,float3(nearMatrix[0].x,nearMatrix[1].x,nearMatrix[2].x)),
                              -dot(n,float3(nearMatrix[0].y,nearMatrix[1].y,nearMatrix[2].y)))*DepthParams.y;
    const float2 slope=clamp(plane*(2*ShadowRange.x/(facing<0?-max(abs(facing),.15):max(abs(facing),.15))),
                             -57.3*ShadowRange.x,57.3*ShadowRange.x);
    float visibility=0;
    [branch] if (blend<1) visibility=(1-blend)*surfaceFilter(nearMap,nearP,true,DepthParams.y,slope*DepthParams.y,softShadowFilter());
    [branch] if (blend>0) visibility+=blend*surfaceFilter(farMap,farP,false,DepthParams.z,slope*DepthParams.z,softShadowFilter());
    visibility=shadowStep(visibility*shadowReceiverFacing(facing,1),oldNear,oldFar,actors,bank,nearMatrix,direction.xyz,p,n);
    if (direction.w>.5) visibility=min(visibility,fineMap.SampleLevel(SmoothFog,uv,0));
    return visibility;
}

float2 dualSurfaceVisibility(float3 p,float3 n,float2 uv,out float2 known,out float2 cloud) {
    bool solar,lunar;
    float sun=surfaceShadowSource(SolarNear,SolarFar,SolarFine,
        float4x4(nlRegisters[208],nlRegisters[209],nlRegisters[210],nlRegisters[211]),
        float4x4(nlRegisters[212],nlRegisters[213],nlRegisters[214],nlRegisters[215]),p,n,nlRegisters[206],uv,solar,
        StepSunNear,StepSunFar,StepSunActors,236);
    float moon=surfaceShadowSource(LunarNear,LunarFar,LunarFine,
        float4x4(nlRegisters[216],nlRegisters[217],nlRegisters[218],nlRegisters[219]),
        float4x4(nlRegisters[220],nlRegisters[221],nlRegisters[222],nlRegisters[223]),p,n,nlRegisters[207],uv,lunar,
        StepMoonNear,StepMoonFar,StepMoonActors,246);
    known=float2(solar,lunar);
    cloud=1;
    if (MoonCloudLayer.x>0 && p.z<MoonCloudLayer.y) {
        if (nlRegisters[206].z>0) cloud.x=moonCloudTransmission(p,nlRegisters[206].xyz,SurfaceCloudField);
        if (nlRegisters[207].z>0) cloud.y=moonCloudTransmission(p,nlRegisters[207].xyz,SurfaceCloudField);
    }
    return float2(sun,moon);
}

float3 dualSurfaceIrradiance(float3 detail,float2 visible) {
    return nlRegisters[224].rgb*(saturate(dot(detail,nlRegisters[206].xyz))*visible.x)+
           nlRegisters[225].rgb*(saturate(dot(detail,nlRegisters[207].xyz))*visible.y);
}
