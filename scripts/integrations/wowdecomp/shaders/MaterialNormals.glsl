layout(set = 0, binding = 3) uniform sampler2D materialNormals;

uint receiverMaterial(uint receiver) {
    if (receiver == 162u) return 10u;
    uint material = receiver & 15u;
    return material >= 10u ? material - 6u : material;
}

bool hasSkinnedNormal(uint receiver) {
    return receiver == 48u || (receiver & 15u) >= 10u;
}

uint materialReceiverClass(uint receiver) {
    // Authored model receivers use the upper bits for their fog bank.
    return (receiver & 15u) <= 1u ? receiver & ~32u : receiver;
}

bool readMaterialNormal(vec2 at, out vec3 world) {
    vec4 sampleNormal = textureLod(materialNormals, at, 0.0);
    vec3 n = sampleNormal.xyz * 2.0 - 1.0;
    float length2 = dot(n, n);
    if (sampleNormal.a < 0.5 || length2 < 0.5 || length2 > 1.5) return false;
    world = normalize(n.x * regs.c[3].xyz + n.y * regs.c[4].xyz + n.z * regs.c[5].xyz);
    return true;
}

vec3 materialSurfaceNormal(vec2 at, uint receiver, vec3 geometric) {
    if (receiver != 160u && receiver != 96u && receiver != 97u && !hasSkinnedNormal(receiver)) return geometric;
    vec3 world;
    return readMaterialNormal(at, world) ? world : geometric;
}
