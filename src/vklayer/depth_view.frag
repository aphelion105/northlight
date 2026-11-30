#version 450
// The world depth, sampled after the world pass and shown in an inset of the world target.
// red: raw depth; green: depth^64 (detail near 1); blue: (1 - depth) * 40 (detail near 0).
// Which channel carries the scene shows whether the client uses standard or reversed depth.
layout(set = 0, binding = 0) uniform sampler2D worldDepth;
layout(push_constant) uniform Push { vec4 inset; } pc;   // xy: inset origin, zw: inset size (pixels)
layout(location = 0) out vec4 colour;

void main()
{
    vec2 uv = (gl_FragCoord.xy - pc.inset.xy) / pc.inset.zw;
    float d = texture(worldDepth, uv).r;
    colour = vec4(d, pow(d, 64.0), clamp((1.0 - d) * 40.0, 0.0, 1.0), 1.0);
}
