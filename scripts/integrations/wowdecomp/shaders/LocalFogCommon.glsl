float viewDepth(vec2 at) {
    vec2 clip = regs.c[0].zw;
    float d = clamp((textureLod(depth, at, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

// Match the atmosphere's depth sample for this half-resolution texel.
vec2 halfResolutionDepthUV(ivec2 pixel) {
    return min((2.0 * vec2(pixel) + vec2(1.5)) * regs.c[0].xy, vec2(1.0) - 0.5 * regs.c[0].xy);
}
