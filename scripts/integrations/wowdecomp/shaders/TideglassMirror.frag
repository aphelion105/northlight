#version 450
layout(set = 0, binding = 13) uniform sampler2D materials;
layout(set = 0, binding = 14) uniform sampler2D colourAtlas;
layout(set = 0, binding = 16, std140) uniform Params { vec4 c[256]; } u;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 lightingDepth;
layout(location = 2) in vec3 eyeRelative;
layout(location = 3) in float planeDistance;
layout(location = 4) flat in int material;
layout(location = 5) in vec3 vertexLight;
layout(location = 0) out vec4 colour;

float addressUv(float x, int mode)
{
    if (mode == 3) return clamp(x, 0.0, 1.0);
    if (mode == 2) return 1.0 - abs(2.0 * fract(x * 0.5) - 1.0);
    return fract(x);
}

void main()
{
    float range = length(eyeRelative);
    if (planeDistance < 0.015) discard;
    if (u.c[99].y > 0.5) {
        if (max(abs(eyeRelative.x), abs(eyeRelative.y)) > u.c[96].w || range <= u.c[99].x ||
            any(lessThan(eyeRelative.xy, u.c[98].xy)) ||
            any(greaterThanEqual(eyeRelative.xy, u.c[98].zw))) discard;
    } else if (range > u.c[96].w) discard;
    vec4 rectangle = texelFetch(materials, ivec2(0, material), 0);
    vec4 parameters = texelFetch(materials, ivec2(1, material), 0);
    vec2 modes = texelFetch(materials, ivec2(2, material), 0).xy;
    vec2 at = vec2(addressUv(uv.x, int(modes.x)), addressUv(uv.y, int(modes.y)));
    vec4 base = textureLod(colourAtlas, rectangle.xy + at * rectangle.zw, 0.0);
    if (base.a < parameters.w) discard;
    vec3 lighting = clamp(u.c[13].rgb + u.c[12].rgb * lightingDepth.x, 0.0, 1.0) * vertexLight;
    float fog = clamp((lightingDepth.y - u.c[15].x) / max(u.c[15].y - u.c[15].x, 1.0), 0.0, 1.0);
    colour = vec4(mix(base.rgb * parameters.rgb * lighting, u.c[14].rgb, fog), 1.0);
}
