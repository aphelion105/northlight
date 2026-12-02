// Real SH cosine convolution for bands 0 and 1, in coefficient order Y00, X, Y, Z.
vec4 probeIrradianceBasis(vec3 normal) {
    return vec4(0.28209479 * 3.14159265, (0.48860251 * 2.0943951) * normal);
}
