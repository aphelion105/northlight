// The original shaders blend in encoded RGB. Replace just the transmitted
// background, preserving the captured foreground and the game's blend curve.
// One scRGB unit represents 80 nits. uiWhite is already in scRGB units.
vec3 hdrInterfaceTransfer(vec3 world, vec3 before, vec3 after, float transmission, float uiWhite) {
    if (transmission <= 0.0) return hdrDecode(after) * uiWhite;
    if (transmission >= 1.0 && all(equal(before, after))) return world;
    vec3 background = hdrEncode(world / max(uiWhite, 1e-5));
    // A multiplicative draw can darken RGB without writing alpha. Bound
    // the surviving background per channel by what remains in the proxy.
    // For ordinary over and additive blending after >= before * T.
    vec3 bound = mix(vec3(transmission), max(after, 0.0) / max(before, vec3(1e-5)),
                     greaterThan(before, vec3(1e-5)));
    return hdrDecode(after + (background - before) * min(bound, vec3(transmission))) * uiWhite;
}
