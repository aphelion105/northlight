// Glass coordinates and velocities are measured in screen heights.
float coatingHash(float2 p) {
    p=frac(p*float2(.1031,.11369));
    p+=dot(p,p.yx+33.33);
    return frac((p.x+p.y)*p.x);
}

float lensEdge(float2 uv,float aspect) {
    float2 d=min(uv,1.0-uv);
    return min(d.x*aspect,d.y);
}

// A curved spine carries paired oblique barbs. Cell staggering and a varying
// inclination break up the repeating pattern without sliding it over the glass.
float frostFrond(float2 p,float pixel) {
    p*=8.5;
    p.x+=.43*p.y;
    p.y+=.49*floor(p.x);
    float seed=coatingHash(floor(p));
    float2 q=frac(p)-.5;
    float2 axis=float2(frac(seed*17.53)*2.0-1.0,seed*2.0-1.0);
    axis*=rsqrt(max(.002,dot(axis,axis)));
    float y=dot(q,axis)*(.90+.28*seed);
    float x=dot(q,float2(-axis.y,axis.x))-(seed-.5)*y*y*.96;
    float envelope=saturate(1.0-abs(y+.03)*2.34);
    float reach=(.22+.16*seed)*envelope*(1.0+.20*sign(x)*(seed-.5));
    float width=max(.008,pixel*8.5);
    float spine=1.0-smoothstep(.005,.012+width,abs(x));
    float count=10.0+6.0*seed;
    float phase=(y-abs(x)*(.64+.55*seed+abs(x)*.68))*count+seed;
    float rib=abs(frac(phase)-.5);
    float tips=saturate((reach-abs(x))*15.0);
    float vane=(1.0-smoothstep(.030,.11+width*6.0,rib))*tips;
    float twigs=(1.0-smoothstep(.02,.13+width*8.0,abs(frac(phase*2.0+abs(x)*21.0)-.5)))*
                saturate(1.0-rib*3.0)*tips;
    float cellFade=saturate((.48-max(abs(q.x),abs(q.y)))*14.0);
    return max(spine*envelope,max(vane,.42*twigs))*smoothstep(0.0,.22,envelope)*cellFade;
}

float4 frostCoating(float2 uv,float aspect,float coverage,float pixel,
                    float ice,float2 slope) {
    float edge=lensEdge(uv,aspect);
    float rim=1.0-smoothstep(.01,.27,edge);
    float load=saturate(coverage);
    float arrival=ice*.80+rim*.30;
    float front=smoothstep(.91-.73*load,1.04-.73*load,arrival);
    float rime=front*smoothstep(.08,.75,ice);
    float2 p=uv*float2(aspect,1.0);
    float fern=frostFrond(p,pixel)*rim*
        smoothstep(.49-.22*load,.74-.26*load,ice*.38+rim*.66);
    float facet=saturate(length(slope)*4.0);
    float alpha=load*(rime*(.24+.32*ice)+fern*(.44-.14*rime));
    float2 offset=slope*float2(.021/aspect,.021)*load;
    float3 glass=rainScene(saturate(uv+offset));
    // The hoarfrost tips scatter skylight; clear ice transmits the local scene.
    float light=saturate(dot(glass,float3(.26,.55,.19)));
    float3 scatter=float3(.70,.81,.90)*(.55+.55*light)+.12*facet;
    return float4(lerp(glass,scatter,saturate(.49+.36*fern+.20*facet)),saturate(alpha));
}

// The adhered dust and clasts stay fixed. Only the passing veil uses the
// integrated wind displacement. Two scales keep a gust broad and broken.
float4 dustCoating(float2 uv,float aspect,float amount,float storm,float2 drift) {
    float2 p=uv*float2(aspect,1.0);
    float edge=1.0-smoothstep(.025,.25,lensEdge(uv,aspect));
    float pocket=coatingSample(p*5.7+float2(23.4,61.3));
    float grit=coatingSample(p*189.0+float2(31.8,13.2));
    float deposit=smoothstep(.40,.81,pocket)*(.16+.84*smoothstep(.49,.87,grit))*(.09+.20*edge);
    float2 wind=p-drift;
    float gust=coatingSample(wind*float2(2.1,4.7)+float2(4.8,17.1));
    float wisps=coatingSample(wind*float2(5.3,17.0)+float2(9.2,3.8));
    float airborne=smoothstep(.36,.83,.72*gust+.28*wisps)*storm*(.04+.21*storm);
    float alpha=(deposit+airborne)*amount;
    float3 powder=lerp(float3(.29,.19,.105),float3(.73,.58,.395),grit);
    float3 scatter=float3(.76,.625,.46);
    return float4(lerp(powder,scatter,airborne/max(deposit+airborne,.0001)),saturate(alpha));
}

float4 sandGrain(float2 d,float radius,float pixel,float seed) {
    float2 q=d/max(radius,.0001);
    float2 axis=float2(seed*2.0-1.0,frac(seed*19.7)*2.0-1.0);
    axis*=rsqrt(max(dot(axis,axis),.0001));
    q=float2(dot(q,axis),dot(q,float2(-axis.y,axis.x)));
    q.x*=1.14+.52*frac(seed*7.31);
    // Intersect sloping faces to give each mineral grain a chipped silhouette.
    float edge=max(abs(q.x)*.91+.26*abs(q.y),abs(q.y+.19*q.x));
    edge=max(edge,.68*abs(q.x-.72*q.y));
    float aa=clamp(pixel/max(radius,.0001),.025,.65);
    float mask=1.0-smoothstep(.72-aa*.5,.72+aa*.5,edge);
    float mineral=frac(seed*47.13);
    float3 body=lerp(float3(.24,.15,.076),float3(.79,.66,.47),mineral);
    float fleck=coatingSample(float2(seed*83.0,seed*29.0)+q*2.7);
    float face=saturate(.33+.62*q.x-.44*q.y+.26*fleck);
    return float4(body*(.67+.55*face)+.10*smoothstep(.47,.67,edge)*face,mask*(.62+.31*mineral));
}
