// Snow sticks to the glass as loose clumps of overlapping ice grains.
// Use local coordinates so the grain pattern stays attached through a thaw.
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
    float2 q = float2(dot(p,axis), dot(p,float2(-axis.y,axis.x)));
    float packing = frac(seed * 13.7);
    float aa = pixel / reach;
    float detail = saturate(1.0 - 6.0 * aa);
    // Each impact has its own orientation, density and two offset lobes.
    // Motion of the inner lobe follows the aggregate's merge phase.
    float2 floc = q * float2(.88 + .31 * packing, 1.15);
    // Sample one of the sixteen snow clumps already used by the world
    // precipitation pass. Leave a guard band at the tile boundaries and
    // use a soft powder core when the texture cannot resolve fine grains.
    float index = floor(frac(seed * 19.73) * 16.0);
    float row = floor(index * .25);
    float2 tile = float2(index - 4.0 * row, row);
    float2 at = floc * (.46 + .05 * sin(shape)) + .5;
    // Integrate a small pixel footprint. The three taps stay in this tile
    // even for tiny flakes and avoid sparkle as the deposit slides.
    float tap = min(.047,aa*.17);
    float grains = (snowSample((tile + clamp(at + float2(tap,0),.01,.99)) * .25)
                  + snowSample((tile + clamp(at + float2(-.5*tap,.866*tap),.01,.99)) * .25)
                  + snowSample((tile + clamp(at - float2(.5*tap,.866*tap),.01,.99)) * .25)) / 3.0;
    float radial = length(floc);
    float core = saturate(1.0 - radial * 1.42);
    float cover = saturate(1.35 * grains + core * (.78 - .56 * detail));
    cover *= saturate((1.0 - radial) / (.21 + aa));
    LENS_BRANCH if (cover <= 0.0) return water;
    float3 glass = rainScene(saturate(uv - delta * float2(.5 / aspect,.5)));
    float light = saturate(dot(glass,float3(.2126,.7152,.0722)));
    float fluff = saturate(grains * 1.34 + .26 * core - .38 * p.y);
    float3 crystal = glass * .20 + float3(.90,.96,1.0) *
        (.48 + .22 * light + .30 * fluff);
    float solid = cover * (.39 + .25 * fluff + .19 * packing) * smoothstep(.015,.72,ice);
    float alpha = solid + (1.0-solid)*water.a;
    return float4((crystal*solid + water.rgb*((1.0-solid)*water.a))/max(alpha,.00001),alpha);
}
