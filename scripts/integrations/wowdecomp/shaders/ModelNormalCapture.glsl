layout(location = 11) in vec3 nlSkinnedNormal;
layout(location = 1) out vec4 nlModelNormal;
vec4 nlCapturedNormal = vec4(0.0);

vec4 nlEncodeModelNormal(vec3 n) {
    float lengthSquared = dot(n, n);
    if (!(lengthSquared > 1e-10)) return vec4(0.0);
    return vec4(0.5 + 0.5 * n * inversesqrt(lengthSquared), 1.0);
}
