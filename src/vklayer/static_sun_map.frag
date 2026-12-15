#version 450
layout(std430, set = 1, binding = 0) readonly buffer CasterArena { uint words[]; } arena;
layout(location = 0) in vec2 cutoutUV;
layout(location = 1) flat in uint material;
layout(location = 0) out float depth;

float addressed(float uv, uint kind) {
    if (kind == 3u) return clamp(uv, 0.0, 1.0);
    if (kind == 2u) return 1.0 - abs(fract(uv * 0.5) * 2.0 - 1.0);
    return fract(uv);
}

void main() {
    uint base = arena.words[3] + material * 11u;
    float cutoff = uintBitsToFloat(arena.words[base + 3u]);
    if (cutoff > 0.0) {
        uvec2 size = uvec2(arena.words[base + 5u], arena.words[base + 6u]);
        uint mode = arena.words[base + 7u];
        vec2 uv = vec2(addressed(cutoutUV.x, mode & 15u), addressed(cutoutUV.y, mode >> 4u));
        uvec2 texel = min(uvec2(uv * vec2(size)), size - 1u);
        uint index = texel.y * size.x + texel.x;
        uint start = arena.words[4] + arena.words[base + 4u];
        if (arena.words[7] == 3u || arena.words[7] == 4u) {
            if ((arena.words[start + index / 32u] & (1u << (index % 32u))) == 0u) discard;
        } else {
            uint alpha = arena.words[start + index] >> 24u;
            if (float(alpha) / 255.0 < cutoff) discard;
        }
    }
    // The Native Vulkan resolve expects a reversed-depth colour map.
    depth = gl_FragCoord.z;
}
