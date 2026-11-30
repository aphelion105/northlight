#version 450
// G1 check (marker mode 4): world-space grid lines drawn from the world depth with the camera read from
// client memory (src/vklayer/frame_state.h). If the view is right the lines stay fixed to the ground while
// the camera turns and moves; a wrong view makes them swim.
// Thin lines every `spacing` yards on world x (red) and y (green); thick ones on the 33.33-yard map chunk
// borders; blue lines every `spacing` yards of height. The sky is left alone.
layout(set = 0, binding = 0) uniform sampler2D worldDepth;
layout(push_constant) uniform Push {
    vec4 area;        // viewport origin and size (pixels)
    vec4 axisX;       // p_world = v.x axisX + v.y axisY + v.z axisZ + origin (D3D view space: x right, y up, z forward)
    vec4 axisY;
    vec4 axisZ;
    vec4 origin;      // the camera position
    vec4 projection;  // px, py, near, far
    vec4 options;     // viewport minDepth, 1/(maxDepth-minDepth), spacing, on
} pc;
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
    if (pc.options.w < 0.5) discard;
    vec2 uv = (gl_FragCoord.xy - pc.area.xy) / pc.area.zw;
    float raw = textureLod(worldDepth, uv, 0.0).r;
    float d = clamp((raw - pc.options.x) * pc.options.y, 0.0, 1.0);
    if (d >= SKY_DEPTH) discard;
    float n = pc.projection.z, f = pc.projection.w;
    float z = n * f / max(f - d * (f - n), 0.00001);
    vec3 v = vec3((uv.x * 2.0 - 1.0) * z / pc.projection.x, (1.0 - uv.y * 2.0) * z / pc.projection.y, z);
    // Camera-relative first, so the large world coordinates are added once.
    vec3 rel = v.x * pc.axisX.xyz + v.y * pc.axisY.xyz + v.z * pc.axisZ.xyz;
    vec3 p = rel + pc.origin.xyz;
    vec3 fine, chunk;
    lines(p, pc.options.z, 1.0, fine);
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
