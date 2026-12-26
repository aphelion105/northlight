#version 450
// Adds the actors' depth to a lamp cube face (blended with MIN). The face holds LocalShadowPS's z/w, which is
// this map's depth too. Regs is the face's caster pixel constants (point_shadow_cubes.inl).
// sphere: squared range, half-texel skew, squared inner radius, far/(far-near).
layout(set = 0, binding = 0) uniform sampler2D actors;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 material; vec4 sphere; } regs;
layout(location = 0) out float nearest;

void main() {
    float depth = texelFetch(actors, ivec2(gl_FragCoord.xy), 0).r;
    if (depth >= 1.0) discard;
    vec4 sphere = regs.sphere;
    float w = 0.1 * sphere.w / (sphere.w - depth);
    vec2 ndc = gl_FragCoord.xy / vec2(textureSize(actors, 0)) * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec3 offset = vec3(ndc.x + sphere.y, ndc.y - sphere.y, 1.0) * w;
    float squared = dot(offset, offset);
    if (squared > sphere.x || squared < sphere.z) discard;
    nearest = depth;
}
