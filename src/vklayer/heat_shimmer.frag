#version 450
layout(binding=0) uniform sampler2D scene;
layout(binding=1) uniform sampler2D depthMap;
layout(binding=2) uniform sampler2D effects;
layout(binding=3) uniform sampler2D magma;
layout(binding=4) uniform sampler2D names;
layout(binding=5) uniform sampler2D otherLiquids;
layout(binding=16,std140) uniform Heat {
    vec4 viewport, pixelSize, projection, mapping;
    vec4 inverseView[4], ranges; // x: lava range in yards
    vec4 control; // seconds, lava available, name mask available, fire count
    vec4 fires[8]; // centre in pixels, forward distance, radius in pixels
    vec4 fireFraction[2];
};
layout(location=0) out vec4 colour;

float distanceAt(float z) {
    return -mapping.y / max(mapping.x-z, 1e-7);
}

bool protectedPixel(ivec2 p) {
    return (control.y>0.5 && texelFetch(otherLiquids,p,0).r<0.5) ||
           any(greaterThan(texelFetch(effects,p,0),vec4(0))) ||
           (control.z>0.5 && texelFetch(names,p,0).r<1.0);
}

void main() {
    vec2 xy=gl_FragCoord.xy;
    ivec2 p=ivec2(xy);
    float behind=distanceAt(texelFetch(depthMap,p,0).r);
    float heat=0.0, front=0.0;
    if(control.y>0.5) {
        // Search down the screen for visible hot surfaces. Project a two-yard
        // plume at each sample's actual distance, including signed fel depth.
        float limit=min(viewport.w*0.18,viewport.w-xy.y);
        for(int i=0;i<10;++i) {
            float rise=floor(1.0+float(i*i)*viewport.w*0.0022);
            if(rise>limit) break;
            vec2 source=texelFetch(magma,p+ivec2(0,int(rise)),0).rg;
            if(source.g!=3.0) continue;
            float z=distanceAt(abs(source.r));
            float h=max(rise*z/(viewport.w*projection.y),rise/(viewport.w*0.18));
            float weight=(1.0-smoothstep(0.0,1.0,h))*(1.0-smoothstep(24.0/65.0,1.0,z/max(0.001,ranges.x)));
            if(z<behind && weight>heat) { heat=weight; front=z; }
        }
    }
    for(int i=0;i<int(control.w);++i) {
        vec4 fire=fires[i];
        vec2 d=(xy-fire.xy)/fire.w;
        if(abs(d.x)>=1.0 || d.y>0.35 || d.y< -3.0 || behind<=fire.z) continue;
        // An occluded flame cannot project a plume above the occluder.
        if(distanceAt(texelFetch(depthMap,ivec2(fire.xy),0).r)<fire.z-0.25) continue;
        float weight=(1.0-smoothstep(0.0,1.0,length(vec2(d.x,(d.y+1.3)*0.61))))
                     *(1.0-smoothstep(14.0/24.0,1.0,fireFraction[i/4][i%4]));
        if(weight>heat) { heat=weight; front=fire.z; }
    }
    if(heat<=0.0 || protectedPixel(p)) discard;
    // Positive phase velocity in screen Y moves the pattern upwards.
    float t=control.x;
    vec2 q=xy*(1080.0/viewport.w);
    float wave=sin(q.y*0.11+t*7.0+sin(q.x*0.08+t*2.0));
    vec2 drift=vec2(wave+0.55*sin(q.y*0.23+q.x*0.09+t*11.0),
                    0.45*sin(q.x*0.14+wave+q.y*0.07+t*4.0));
    vec2 sampleAt=xy+drift*heat*max(0.85,viewport.w/600.0);
    ivec2 base=ivec2(floor(sampleAt-0.5));
    if(any(lessThan(base,ivec2(0))) || any(greaterThanEqual(base+1,textureSize(scene,0)))) discard;
    // Check all four pixels contributing to the filtered colour.
    for(int i=0;i<4;++i) {
        ivec2 tap=base+ivec2(i&1,i>>1);
        if(distanceAt(texelFetch(depthMap,tap,0).r)<=front || protectedPixel(tap)) discard;
    }
    colour=textureLod(scene,sampleAt*pixelSize.xy,0.0);
}
