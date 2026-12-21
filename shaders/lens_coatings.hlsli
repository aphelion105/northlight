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

// The frost material contains the large irregular ice front as well as
// the crystalline deposits. Grow out from its dense patches first. Use
// local height changes for faceted refraction and a fine scattering rim.
float4 frostCoating(float2 uv,float aspect,float coverage,float pixel,
                    float ice,float2 slope) {
    float edge=lensEdge(uv,aspect);
    float load=saturate(coverage);
    float2 p=uv*float2(aspect,1.0);
    float grain=coatingHash(floor(p*872.0))-.5;
    float detail=saturate(1.42-720.0*pixel);
    float field=ice+.11*grain*detail;
    float rim=1.0-smoothstep(.005,.15,edge);
    // Thin the fringe inward, keeping the corners colder than the sides.
    float2 border=min(uv,1.0-uv)*float2(aspect,1.0);
    float corner=saturate(1.0-3.1*(border.x+border.y));
    float density=field+.15*rim+.20*corner-.92*edge;
    float front=smoothstep(.77-.68*load,.96-.68*load,density);
    float facet=saturate(length(slope)*5.5);
    float rime=front*smoothstep(.015,.46,ice);
    float limit=1.0-smoothstep(.08+.06*corner,.27,edge);
    float alpha=load*limit*saturate(rime*(.30+.42*field)+.24*facet+.12*rim*rim);
    float2 offset=slope*float2(.017/aspect,.017)*load;
    float3 glass=rainScene(saturate(uv+offset));
    float light=saturate(dot(glass,float3(.26,.55,.19)));
    float glint=saturate(dot(slope,float2(-5.4,-7.3)));
    float3 scatter=float3(.78,.89,1.0)*(.46+.42*light+.24*field)+.29*glint;
    return float4(lerp(glass,scatter,saturate(.38+.45*field+.23*facet)),alpha);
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
