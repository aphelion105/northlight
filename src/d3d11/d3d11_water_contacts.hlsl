// The current stock-depth waterline drives both motion impulses and standing
// foam. Transport the previous field in world space as the camera moves.
Texture2D<float> contactMarks:register(t0);
Texture2D<float4> oldState:register(t1);
Texture2D<float4> terrain:register(t2);
SamplerState groundSampler:register(s0);
cbuffer Step:register(b0) {
    int2 shift; uint cells; uint medium;
    float courant,dt,viscosity,shore;
    float2 origin; float cellSize,seconds;
}
float mark(int2 p) {return max(0,contactMarks.Load(int3(p,0)));}
float4 WaterContactStep(float4 raster:SV_Position):SV_Target {
    int2 p=int2(raster.xy),source=p+shift;
    float4 previous=oldState.Load(int3(source,0));
    if (dt<=0) return previous;
    float4 neighbors=oldState.Load(int3(source+int2(1,0),0))+oldState.Load(int3(source-int2(1,0),0))+
        oldState.Load(int3(source+int2(0,1),0))+oldState.Load(int3(source-int2(0,1),0));
    float crossing=contactMarks.Load(int3(p,0));
    if (crossing<0) crossing=medium==1?previous.a:0;
    float adjacent=max(max(mark(p+int2(1,0)),mark(p-int2(1,0))),max(mark(p+int2(0,1)),mark(p-int2(0,1))));
    float shoulder=max(max(mark(p+int2(2,0)),mark(p-int2(2,0))),max(mark(p+int2(0,2)),mark(p-int2(0,2))));
    float foam=max(crossing,max(.73*adjacent,.28*shoulder));
    float activity=abs(crossing-previous.a);
    if (medium==2) {
        float stirred=lerp(previous.r,neighbors.r*.25,1-exp(-7*dt));
        stirred=max(0,stirred*exp(-dt/2.5)-dt*.22);
        stirred=lerp(stirred,max(stirred,saturate(foam*.9+activity)),1-exp(-10*dt));
        return float4(stirred,0,0,crossing);
    }
    float lap=neighbors.r-4*previous.r;
    float next=(2*previous.r-previous.g+courant*lap)*(medium==1?.97:.99)+viscosity*lap;
    next-=.09*(crossing-previous.a);
    float2 world=origin+raster.xy*cellSize;
    if (shore>0) {
        float4 bed=terrain.SampleLevel(groundSampler,raster.xy/cells,0);
        if (bed.g>.5 && bed.a>.99) {
            float depth=bed.b-bed.r;
            if (depth<=.02) return 0;
            float wander=sin(world.x*.13+sin(world.y*.07)*2)*1.7+sin(world.y*.11-world.x*.05)*1.3;
            next+=shore*sin(depth*2+seconds*2.5+wander)*exp(-depth/5)*saturate(depth);
        }
    }
    float lasting=medium==1?lerp(previous.b,foam,1-exp(-dt/.3)):max(previous.b*exp(-2.45*dt),foam*(1-exp(-dt/.06))+previous.b*exp(-dt/.06));
    return float4(next,previous.r,lasting,crossing);
}
