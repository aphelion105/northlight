// Coordinates and particle dimensions are in screen heights. The two scene
// reads approximate direct transmission and one return from the water rim.
float rainChannel(float phaseWave) {
    float wave = abs(phaseWave);
    return wave * wave * (3.0 - 2.0 * wave);
}

float4 rainGlass(float2 uv, float2 delta, float radius, float tail, float bend,
                 float seed, float angle, float aspect, float pixel, float headScale, float rimNormal) {
    float beadRadius = radius * headScale;
    float2 down = float2(sin(angle), cos(angle)), side = float2(down.y, -down.x);
    float along = dot(delta, down), across = dot(delta, side);
    float headAlong = dot(uv * float2(aspect, 1) - delta, down);
    float up = clamp(-along, 0.0, tail);
    float frequency = 3.5 + 3.0 * seed;
    float phase = headAlong * frequency + seed * 11.0;
    float phaseWave = frac(phase - up * frequency) * 2.0 - 1.0;
    float wave = rainChannel(phaseWave);
    float center = bend * (wave - rainChannel(frac(phase) * 2.0 - 1.0));
    float t = up / max(tail, .00001);
    float width = radius * (.23 + .45 * seed + .23 * wave) * (1.0 - .50 * t);
    float2 strand = float2(across - center, along + up);
    float strandEdge = width - length(strand);
    // A resting contact line is almost circular. Elongation grows as a run forms.
    float resting = saturate(1.0 - tail / max(2.0 * radius, .00001));
    float stretch = lerp(.10 + .14 * seed, .015 + .055 * seed, resting);
    float2 bead = float2(across * (1.0 + stretch), along * (1.0 - .5 * stretch));
    float beadEdge = beadRadius - length(bead);
    // Round the neck where the smaller cross section flows into the head.
    float neck = max(beadRadius * .32, .00001);
    float head = saturate(.5 + .5 * (beadEdge - strandEdge) / neck);
    float edge = lerp(strandEdge, beadEdge, head) + neck * head * (1.0 - head);
    float coverage = saturate(.5 + edge / max(pixel, .00001));
    if (coverage <= 0.0) return float4(0,0,0,0);

    // Turn the cross-section normal with the local tangent of the wet channel.
    float slope = bend * frequency * 12.0 * phaseWave * (1.0 - abs(phaseWave));
    float2 wall = float2(1.0, -slope) * rsqrt(1.0 + slope * slope);
    float2 strandNormal = (wall * strand.x + float2(-wall.y, wall.x) * strand.y) / max(width,.00001);
    // The projected normal of a spherical cap grows linearly from its apex.
    // Lower caps displace the background less and lose the steep reflecting rim.
    float2 beadNormal = bead * (rimNormal / max(beadRadius,.00001));
    float2 section = lerp(strandNormal * (.68 + .32 * headScale), beadNormal, head);
    float2 n = side * section.x + down * section.y;
    float steepness = saturate(dot(n,n));
    float nz = sqrt(max(1.0 - steepness, .001));
    float2 ray = n * float2(1.0 / aspect, 1.0);
    // Refract the view ray at an air/water interface (index ratio 1 / 1.333).
    // Dividing its lateral component by its depth gives the screen displacement.
    float bendFactor = sqrt(1.0 - .5625 * steepness) - .75 * nz;
    float distanceToScene = .11 + 1.8 * lerp(width, beadRadius, head);
    float2 throughUV = uv - ray * (distanceToScene * bendFactor / (.75 + bendFactor * nz));
    float3 through = rainScene(saturate(throughUV));
    // A steep far wall can return light from elsewhere in the visible frame.
    // Fade back to transmission when the returned direction leaves the screen.
    float2 returnUV = uv + ray * (.72 + .16 * nz);
    float2 border = min(returnUV, 1.0 - returnUV) * float2(aspect, 1.0);
    float inFrame = saturate(32.0 * min(border.x, border.y));
    float rim = smoothstep(.43, .69, steepness);
    float3 returned = rainScene(saturate(returnUV));
    float3 color = lerp(through, returned, (.02 + .94 * rim) * inFrame);
    color *= 1.0 - .12 * rim;
    return float4(color, coverage);
}
