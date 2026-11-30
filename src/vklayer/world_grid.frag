#version 450
// G1 check (marker mode 4): world-space grid lines drawn from the world depth with the camera read from
// client memory (src/vklayer/frame_state.h). If the view is right the lines stay fixed to the ground while
// the camera turns and moves; a wrong view makes them swim.
// Thin lines every `spacing` yards on world x (red) and y (green); thick ones on the 33.33-yard map chunk
// borders; blue lines every `spacing` yards of height. The sky is left alone.
layout(set = 0, binding = 0) uniform sampler2D worldDepth;
layout(location = 0) in vec2 effectUV;   // 0..1 across the viewport
// The world camera rows of src/core/effect_registers.h (cameraRows), and the grid's own row (nlvk::gridRows).
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#define ImageAndClip regs.c[0]  // 1/width, 1/height, near, far
#define Lighting regs.c[1]      // projection x/y scales, w from z, viewport minDepth
#define DepthScale regs.c[2].x  // 1/(maxDepth-minDepth)
// p_world = v.x c3 + v.y c4 + v.z c5 + c6 (the inverse view; D3D view space: x right, y up, z forward)
#define Grid regs.c[7]          // spacing, on
layout(location = 0) out vec4 colour;

const float SKY_DEPTH = 0.99999;
const float CHUNK = 533.33333 / 16.0;

// Coverage of a line at every multiple of step, about `pixels` wide on screen.
float lines(vec3 p, float step, float pixels, out vec3 which)
{
    vec3 g = p / step;
    vec3 d = abs(fract(g - 0.5) - 0.5) / max(fwidth(g), vec3(1e-5));
    which = vec3(1.0) - clamp(d / pixels, 0.0, 1.0);
    return max(which.x, max(which.y, which.z));
}

void main()
{
    if (Grid.y < 0.5) discard;
    vec2 uv = effectUV;
    float raw = textureLod(worldDepth, uv, 0.0).r;
    float d = clamp((raw - Lighting.w) * DepthScale, 0.0, 1.0);
    if (d >= SKY_DEPTH) discard;
    float n = ImageAndClip.z, f = ImageAndClip.w;
    float z = n * f / max(f - d * (f - n), 0.00001);
    vec3 v = vec3((uv.x * 2.0 - 1.0) * z / Lighting.x, (1.0 - uv.y * 2.0) * z / Lighting.y, z);
    // Camera-relative first, so the large world coordinates are added once.
    vec3 rel = v.x * regs.c[3].xyz + v.y * regs.c[4].xyz + v.z * regs.c[5].xyz;
    vec3 p = rel + regs.c[6].xyz;
    vec3 fine, chunk;
    lines(p, Grid.x, 1.0, fine);
    lines(p, CHUNK, 2.5, chunk);
    vec3 c = vec3(0.0);
    float a = 0.0;
    c += vec3(1.0, 0.15, 0.1) * fine.x;  a = max(a, fine.x * 0.8);
    c += vec3(0.1, 1.0, 0.15) * fine.y;  a = max(a, fine.y * 0.8);
    c += vec3(0.2, 0.4, 1.0) * fine.z;   a = max(a, fine.z * 0.5);
    float thick = max(chunk.x, chunk.y);
    c = mix(c, vec3(1.0, 1.0, 0.2), thick);
    a = max(a, thick);
    if (a <= 0.0) discard;
    colour = vec4(c / max(max(c.r, max(c.g, c.b)), 1.0), a);
}
