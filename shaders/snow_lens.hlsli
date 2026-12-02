// Lens coordinates use screen heights. Fold the crystal into one of its six
// arms so all branches and facets can be evaluated without a texture atlas.
float4 snowGlass(float2 uv, float2 delta, float radius, float tail, float bend,
                 float ice, float seed, float shape, float angle, float aspect, float pixel) {
    float4 water = float4(0,0,0,0);
    // Negative phase carries the remaining bead radius relative to its wet track.
    float liquid = 1.0 - max(ice, 0.0);
    float headScale = saturate(ice + 2.0);
    float rimNormal = ice < 0.0 ? shape : 1.0;
    LENS_BRANCH if (liquid > .01)
        water = rainGlass(uv, delta, radius * sqrt(liquid), tail, bend, seed, angle, aspect, pixel, headScale, rimNormal);

    LENS_BRANCH if (ice <= .002) return water;
    float reach = radius * sqrt(ice) * (1.20 + .32 * seed);
    // Almost every pixel in a long meltwater channel misses the icy head.
    LENS_BRANCH if (dot(delta,delta) > (reach + pixel) * (reach + pixel)) return water;
    float2 p = delta / reach;
    float a = seed * 6.2831853;
    float2 axis = float2(cos(a),sin(a));
    float2 q = abs(float2(dot(p,axis), dot(p,float2(-axis.y,axis.x))));
    float axial = dot(q,float2(.5,.8660254));
    float2 arm = axial > q.x ? float2(axial,abs(dot(q,float2(.8660254,-.5)))) : q;
    float u = arm.x, v = arm.y;
    float packing = frac(seed * 13.7);
    float core = (.16 + .22 * packing) - u;
    float spine = min(1.0-u, (.036+.072*packing)*(1.0-.65*u)-v);
    // Offset successive pairs of barbs along the spine. Thin tips recede
    // faster than the dense centre as the remaining ice becomes translucent.
    float spacing = .22 + .06*packing;
    float root = u - .60*v;
    float tooth = abs(frac(root/spacing + .5 + .025*sin(shape)) - .5) * spacing;
    float barb = min(min(.038+.036*packing-tooth, (.33-.25*u)*ice-v), min(root-.20,.90-root));
    float edge = max(core,max(spine,barb));
    float aa = max(pixel / reach,.007);
    float cover = saturate(.5 + edge / aa);
    LENS_BRANCH if (cover <= 0.0) return water;
    float relief = saturate(edge / (.10+.06*packing));
    float facet = saturate(.5 + (u*.32-v)*2.1);
    float3 background = rainScene(uv);
    float light = saturate(dot(background,float3(.2126,.7152,.0722)));
    float3 crystal = float3(.84,.91,.98) * ((.40+.44*light)+.18*relief+.10*facet);
    float solid = cover * (.47+.38*relief+.10*packing) * smoothstep(.015,.72,ice);
    float alpha = solid + (1.0-solid)*water.a;
    return float4((crystal*solid + water.rgb*((1.0-solid)*water.a))/max(alpha,.00001),alpha);
}
