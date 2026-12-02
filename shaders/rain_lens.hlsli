// Coordinates and particle dimensions are in screen heights. The two scene
// reads approximate direct transmission and one return from the water rim.
float rainChannel(float along, float seed) {
    float wave = abs(frac(along * (3.5 + 3.0 * seed) + seed * 11.0) * 2.0 - 1.0);
    return wave * wave * (3.0 - 2.0 * wave);
}

float4 rainGlass(float2 uv, float2 delta, float radius, float tail, float bend,
                 float seed, float angle, float aspect, float pixel) {
    float2 down = float2(sin(angle), cos(angle)), side = float2(down.y, -down.x);
    float along = dot(delta, down), across = dot(delta, side);
    float headAlong = dot(uv * float2(aspect, 1) - delta, down);
    float up = clamp(-along, 0.0, tail);
    float wave = rainChannel(headAlong - up, seed);
    float center = bend * (wave - rainChannel(headAlong, seed));
    float t = up / max(tail, .00001);
    float width = radius * (.47 + .29 * wave) * (1.0 - .50 * t);
    float2 strand = float2(across - center, along + up);
    float strandEdge = width - length(strand);
    float2 bead = float2(across * (1.07 + .18 * seed), along * (.90 + .10 * seed));
    float beadEdge = radius - length(bead);
    // Round the neck where the smaller cross section flows into the head.
    float neck = radius * .32;
    float head = saturate(.5 + .5 * (beadEdge - strandEdge) / neck);
    float edge = lerp(strandEdge, beadEdge, head) + neck * head * (1.0 - head);
    float coverage = saturate(.5 + edge / max(pixel, .00001));
    if (coverage <= 0.0) return float4(0,0,0,0);

    float2 section = lerp(strand / max(width,.00001), bead / radius, head);
    float2 n = side * section.x + down * section.y;
    float steepness = saturate(dot(n,n));
    float nz = sqrt(max(1.0 - steepness, .001));
    float2 ray = n * float2(1.0 / aspect, 1.0);
    float throwDistance = (.055 + 3.0 * radius) * lerp(.67, 1.0, head);
    float3 through = rainScene(uv - ray * throwDistance / (.46 + nz));
    // Near the water/air critical angle the far wall returns light from
    // the opposite side of the scene. Sample it once, without ray marching.
    float returned = smoothstep(.46, .69, steepness);
    float2 returnUV = lerp(uv, float2(.5,.5), .74) + ray * (.62 + .20 * nz);
    returnUV.y += .34 * n.x;
    float3 bounce = rainScene(returnUV);
    float3 color = lerp(through, bounce, .025 + .91 * returned);
    color *= 1.0 + returned * (.28 - .76 * saturate(.5 + .42*n.x + .38*n.y));
    return float4(color, coverage);
}
