#version 450
// The world depth, sampled after the world pass and shown in an inset of the world target.
// red: raw depth; green: depth^64 (detail near 1); blue: (1 - depth) * 40 (detail near 0).
// Which channel carries the scene shows whether the client uses standard or reversed depth.
layout(set = 0, binding = 0) uniform sampler2D worldDepth;
layout(location = 0) in vec2 effectUV;   // 0..1 across the inset (the pass's viewport)
layout(location = 0) out vec4 colour;

void main()
{
    float d = texture(worldDepth, effectUV).r;
    colour = vec4(d, pow(d, 64.0), clamp((1.0 - d) * 40.0, 0.0, 1.0), 1.0);
}
