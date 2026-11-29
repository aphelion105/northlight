#version 450
layout(set = 0, binding = 0) uniform sampler2D liquidMask;
layout(set = 0, binding = 16, std140) uniform Params { vec4 c[256]; } u;
layout(location = 0) out vec4 result;

void main()
{
    const ivec2 grid = ivec2(48, 32);
    ivec2 size = textureSize(liquidMask, 0);
    float best = 1e8;
    float height = 0.0;
    for (int y = 0; y < grid.y; ++y) {
        for (int x = 0; x < grid.x; ++x) {
            vec2 at = (vec2(x, y) + 0.5) / vec2(grid);
            ivec2 pixel = ivec2(at * vec2(size));
            vec2 surface = texelFetch(liquidMask, pixel, 0).rg;
            surface.y = floor(surface.y);
#ifdef TIDEGLASS_MAGMA_PLANE
            if (!(surface.y == 3.0 || surface.y == 5.0)) continue;
#else
            if (surface.y < u.c[92].x || surface.y > u.c[92].y) continue;
#endif
            float viewZ = u.c[3].y / (surface.x - u.c[3].x);
            vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
            vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
            vec2 ray = (ndc - u.c[2].zw) / u.c[2].xy;
            float z = dot(vec3(ray, 1.0), vec3(u.c[4].z, u.c[5].z, u.c[6].z)) * viewZ + u.c[7].z;
            float distance = length(vec3(ray, 1.0)) * viewZ;
            float score = distance * (1.0 + 0.75 * abs(at.x - 0.5));
#ifndef TIDEGLASS_MAGMA_PLANE
            if (!(z < u.c[7].z)) continue;
#endif
            if (viewZ > 0.0 && score < best) {
                best = score;
                height = z;
            }
        }
    }
    result = vec4(height, best < 1e8 ? 1.0 : 0.0, 0.0, 1.0);
}
