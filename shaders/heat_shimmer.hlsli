// Shared by the two Vulkan hosts, SM3 and SM5. Coordinates are in pixels,
// with the first centre at (0.5, 0.5). The host supplies point samples of
// opaque depth, visible magma distance and protected foreground coverage.
#ifndef HEAT_GLSL
#define vec2 float2
#define vec4 float4
#define HEAT_LOOP [loop]
#else
#define HEAT_LOOP
#endif

float heatDistance(float z) {
    return -heatMapping.y / max(heatMapping.x-z,1e-7);
}

vec2 heatSample(vec2 xy) {
    float behind=heatDistance(heatDepth(xy));
    float heat=0.0, front=0.0;
    float height=heatScreen.y;
    if(heatControl.y>0.5) {
        // Search downwards for a two-yard column of hot air.
        float limit=min(height*0.18,height-xy.y);
        HEAT_LOOP for(int i=0;i<10;++i) {
            float rise=floor(1.0+float(i*i)*height*0.0022);
            if(rise>limit) break;
            float z=heatMagma(xy+vec2(0.0,rise));
            if(z<=0.0 || z>=behind) continue;
            float h=max(rise*z/(height*heatMapping.z),rise/(height*0.18));
            float weight=(1.0-smoothstep(0.0,1.0,h))*(1.0-smoothstep(24.0/65.0,1.0,z/max(0.001,heatRanges.x)));
            if(weight>heat) { heat=weight; front=z; }
        }
    }
    HEAT_LOOP for(uint i=0;i<8u;++i) {
        if(float(i)>=heatControl.w) break;
        vec4 fire=heatFires[i];
        vec2 d=(xy-fire.xy)/fire.w;
        if(abs(d.x)>=1.0 || d.y>0.35 || d.y< -3.0 || behind<=fire.z) continue;
        if(heatDistance(heatDepth(floor(fire.xy)+0.5))<fire.z-0.25) continue;
        float weight=(1.0-smoothstep(0.0,1.0,length(vec2(d.x,(d.y+1.3)*0.61))))
                     *(1.0-smoothstep(14.0/24.0,1.0,heatFraction[i/4u][i%4u]));
        if(weight>heat) { heat=weight; front=fire.z; }
    }
    if(heat<=0.0 || heatProtected(xy)) discard;
    float t=heatControl.x;
    vec2 q=xy*(1080.0/height);
    float wave=sin(q.y*0.11+t*7.0+sin(q.x*0.08+t*2.0));
    vec2 drift=vec2(wave+0.55*sin(q.y*0.23+q.x*0.09+t*11.0),
                    0.45*sin(q.x*0.14+wave+q.y*0.07+t*4.0));
    vec2 sampleAt=xy+drift*heat*max(0.85,height/600.0);
    vec2 base=floor(sampleAt-0.5)+0.5;
    if(base.x<0.0 || base.y<0.0 || base.x+1.0>=heatScreen.x || base.y+1.0>=height) discard;
    // Reject the whole bilinear footprint if any tap crosses an occluder.
    HEAT_LOOP for(uint j=0;j<4u;++j) {
        vec2 tap=base+vec2(float(j%2u),float(j/2u));
        if(heatDistance(heatDepth(tap))<=front || heatProtected(tap)) discard;
    }
    return sampleAt*heatScreen.zw;
}

#undef HEAT_LOOP
#ifndef HEAT_GLSL
#undef vec2
#undef vec4
#endif
