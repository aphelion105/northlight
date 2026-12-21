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
    float frequency = .95 + 1.15 * seed;
    float phase = headAlong * frequency + seed * 11.0;
    float phaseWave = frac(phase - up * frequency) * 2.0 - 1.0;
    float wave = rainChannel(phaseWave);
    float center = bend * (wave - rainChannel(frac(phase) * 2.0 - 1.0));
    float t = up / (tail + .000001);
    // A continuous wet channel retains a meniscus even after the head drains.
    float wetWidth = radius * (.26 + .075 * seed + .16 * wave) * (1.0 - .60 * t);
    // Filter both sides of a subpixel film over a finite footprint. Keep
    // its original area in the opacity below. Never widen the bead.
    float width = max(wetWidth, min(2.2 * pixel, .65 * radius));
    float2 strand = float2(across - center, along + up);
    float strandEdge = width - length(strand);
    // A resting contact line is almost circular. Elongation grows as a run forms.
    float stretch = .015 + .055 * seed + .125 * saturate(tail / (2.0 * radius));
    float2 bead = float2(across * (1.0 + stretch), along * (1.0 - .5 * stretch));
    float beadEdge = beadRadius - length(bead);
    // Round the neck where the smaller cross section flows into the head.
    float neck = max(beadRadius * .32, .00001);
    float head = saturate(.5 + .5 * (beadEdge - strandEdge) / neck);
    float edge = lerp(strandEdge, beadEdge, head) + neck * head * (1.0 - head);
    float invPixel = 1.0 / max(pixel, .00001);
    float coverage = saturate(.5 + edge * invPixel);
    // Cross-fade deposited segments along the flow. A cut through a wet
    // stripe has no transverse wall to catch a second circular reflection.
    float invWidth = 1.0 / (width + .36 * pixel);
    float endFade = saturate(.5 + .5 * min(-along, tail + along) * invWidth);
    // A donor points away from its receiver. Negative shape values
    // encode the contact plane, in donor radii. Fade the submerged side
    // before shading so a second glint cannot cross the merged surface.
    float invBead = 1.0 / (beadRadius + .000001);
    float capFade = saturate((along * invBead + 3.0 + rimNormal) * 2.0);
    // Fade film progressively behind the cap. The far end has no hard
    // silhouette even while a long stream is at its length limit.
    float film = saturate(min(2.4 * (1.0 - t), .46 * wetWidth * invPixel));
    coverage *= lerp(endFade * film, capFade, head);
    if (coverage <= 0.0) return float4(0,0,0,0);

    // The local bend is below two degrees. Use the same channel axis
    // for the filtered wall normal and its reflected ray.
    float2 strandNormal = float2(strand.x * invWidth, 0.0);
    // The projected normal of a spherical cap grows linearly from its apex.
    // Lower caps displace the background less and lose the steep reflecting rim.
    float2 beadNormal = bead * (saturate(abs(rimNormal)) * invBead);
    float2 section = lerp(strandNormal * (.86 + .14 * headScale), beadNormal, head);
    float2 n = side * section.x + down * section.y;
    float steepness = saturate(dot(n,n));
    float nz = sqrt(max(1.0 - steepness, .001));
    float2 uvScale = float2(1.0 / aspect, 1.0);
    float2 ray = n * uvScale;
    // Refract the view ray at an air/water interface (index ratio 1 / 1.333).
    // Dividing its lateral component by its depth gives the screen displacement.
    float bendFactor = sqrt(1.0 - .5625 * steepness) - .75 * nz;
    // A flat film can only displace the background locally. The deep
    // refraction of the spherical cap must not extend down the whole run.
    float distanceToScene = lerp(5.5 * width, .11 + 1.8 * beadRadius, head);
    float2 throughUV = uv - ray * (distanceToScene * bendFactor / (.75 + bendFactor * nz));
    float3 through = rainScene(saturate(throughUV));
    // A steep far wall can return light from elsewhere in the visible frame.
    // Fade back to transmission when the returned direction leaves the screen.
    // Adjacent subpixel samples of a wall must not scan the whole scene.
    // Use one representative return direction per side of the channel.
    float2 wallRay = side * (section.x < 0.0 ? -.66 : .66);
    float2 returnUV = uv + lerp(wallRay, n * (.72 + .16 * nz), head) * uvScale;
    float2 border = min(returnUV, 1.0 - returnUV) * float2(aspect, 1.0);
    float inFrame = saturate(32.0 * min(border.x, border.y));
    // A pin-sharp rim aliases into dots on a narrow wet track. Spread
    // its response across the wall, keeping the glint on the cap sharp.
    float rim = saturate(lerp(2.0 * abs(section.x) - .72, (steepness - .43) / .26, head));
    rim = rim * rim * (3.0 - 2.0 * rim);
    float3 returned = rainScene(saturate(returnUV));
    float3 color = lerp(through, returned, (.96 * rim) * inFrame);
    // Reflect a small, high sky light on the upper shoulder. Its image
    // stays inside the outline even on a flat fog background. The opposite
    // side catches a broader band of focused light through the water.
    float2 spark = n + float2(.28,.48);
    float glint = saturate(1.0 - dot(spark,spark) * 17.0);
    float focus = saturate((dot(n,float2(.46,.89)) - .32) * 1.78);
    color *= 1.0 - .26 * rim;
    color += head * (.64 * glint * glint + .31 * focus * focus);
    // Opposite light and dark walls make a channel visible over bright rain.
    color += (.32 * rim * saturate(.5 - .5 * section.x)) * (1.0 - head);
    return float4(color, coverage);
}
