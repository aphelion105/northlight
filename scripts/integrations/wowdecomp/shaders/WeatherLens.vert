#version 450
#ifndef NORTHLIGHT_LAYER_RAIN
layout(set = 0, binding = 15) uniform sampler2D particles;
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 2) out vec4 texcoord0;
layout(location = 3) out vec4 texcoord1;
layout(location = 4) out vec4 texcoord2;
layout(location = 5) out vec4 texcoord3;

const vec2 corner[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));

void main() {
    int particle = gl_VertexIndex / 6;
#ifdef NORTHLIGHT_LAYER_RAIN
    int pairRow = 11 + (particle / 2) * 5;
    int second = particle & 1;
    vec4 centers = regs.c[pairRow];
    vec2 center = second == 0 ? centers.xy : centers.zw;
    int row = pairRow + second * 2;
    vec4 flow = regs.c[row + 1], shape = regs.c[row + 2];
#else
    vec2 center = texelFetch(particles, ivec2(0, particle), 0).xy;
    vec4 flow = texelFetch(particles, ivec2(1, particle), 0);
    vec4 shape = texelFetch(particles, ivec2(2, particle), 0);
#endif
    vec2 down = vec2(sin(shape.w), cos(shape.w));
    float extent = flow.w > 0.002 ? flow.x * 1.7 + abs(regs.c[0].y) : flow.x * 1.15;
    float width = extent + abs(flow.z);
    vec2 p = mix(vec2(-width, -flow.y - extent), vec2(width, extent), corner[gl_VertexIndex % 6]);
    vec2 local = p.x * vec2(down.y, -down.x) + p.y * down;
    vec2 uv = (center + local) / vec2(regs.c[10].z, 1.0);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    texcoord0 = vec4(uv, 0.0, 1.0);
    texcoord1 = vec4(local, 0.0, 1.0);
    texcoord2 = flow;
    texcoord3 = shape;
}
