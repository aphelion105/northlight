// D3D9 world_effects_composite.hlsl and auto_bump_normal.hlsl evaluate
// the same lobes after validating the material capture at the scene depth.
float3 celestialSurfaceSpecular(float distance,float3 position,float3 normal,float3 detail,float2 material) {
    float3 eye=-normalize(position);
    if (nlRegisters[199].w>0) {
        if (distance>=nlRegisters[201].w) return 0;
        float3 light=nlRegisters[199].xyz;
        bool terrain=material.x==1;
        float3 finishInfo=nlRegisters[203].xyz;
        float power=terrain?24-8*finishInfo.y-12*finishInfo.z:40+60*finishInfo.x;
        float lobe=pow(max(saturate(dot(detail,normalize(light+eye))),.00001),power);
        float side=dot(eye.xy,float2(-light.y,light.x));
        float finish=terrain?(.75-.32*finishInfo.z)*lerp(1,exp2(-22*side*side),finishInfo.y):(.48+.24*finishInfo.x);
        float front=saturate(4*min(dot(normal,light),dot(normal,eye)));
        float fade=saturate((nlRegisters[201].w-distance)/max(.25*nlRegisters[201].w,1));
        return nlRegisters[201].rgb*(lobe*front*fade*finish*nlRegisters[199].w*material.y);
    }
    if (material.x!=1 || nlRegisters[200].w<=0 || distance>=nlRegisters[202].w) return 0;
    float3 light=nlRegisters[200].xyz;
    float side=dot(eye.xy,float2(-light.y,light.x));
    float height=eye.z-light.z-dot(normal.xy,light.xy);
    float lobe=exp2(-180*side*side-5*height*height)*saturate(-4*dot(eye.xy,light.xy));
    float2 ground=InverseView[3].xy+position.xy;
    float warp=frac(dot(ground,float2(-.068,.15)))-.5;
    float phase=dot(ground,float2(.79,.40))+1.1*warp*(.5-abs(warp));
    float crest=saturate(1-3.6*abs(frac(phase)-.5));
    float surfaceAngle=saturate(dot(normal,eye));
    float resolved=saturate(surfaceAngle*ScreenSize.y/(22*distance));
    float crestWeight=resolved*resolved;
    crestWeight*=1+.8*(1-crestWeight);
    float ridge=lerp(.26,.17+1.10*crest*crest,crestWeight);
    float grain=saturate(.88+2*dot(detail-normal,light));
    float grazing=1-.8*surfaceAngle;grazing*=grazing;
    float fade=saturate((nlRegisters[202].w-distance)*.0125);
    return nlRegisters[202].rgb*(lobe*grazing*ridge*grain*saturate(4*(normal.z-.65))*fade*nlRegisters[200].w*material.y);
}

float lampSurfaceSpecular(float distance,float3 eye,float3 normal,float3 light,bool rim) {
    float alignment=saturate(dot(normal,normalize(light+eye)));
    float facing=saturate(4*dot(normal,light));
    float lobe=pow(max(alignment,.00001),38)*facing;
    if (rim) lobe=max(lobe,(.20+.5*alignment*alignment)*(.45+.55*facing));
    return lobe*saturate((nlRegisters[201].w-distance)/12)*nlRegisters[203].w*nlRegisters[204].w;
}
