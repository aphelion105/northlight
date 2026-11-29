#version 450
layout(set = 0, binding = 0) uniform sampler2D surface;
layout(set = 0, binding = 16, std140) uniform Params { vec4 c[256]; } u;
layout(location = 0) in vec2 uv;
layout(location = 1) in float planeDistance;
layout(location = 2) in float viewDepth;
layout(location = 3) in float diffuse;
layout(location = 0) out vec4 colour;

void main()
{
    if (planeDistance < 0.015) discard;
    vec4 source = texture(surface, uv);
    float fog = clamp((viewDepth - u.c[15].x) / max(u.c[15].y - u.c[15].x, 1.0), 0.0, 1.0);
    vec3 lighting = clamp(u.c[13].rgb + u.c[12].rgb * diffuse, 0.0, 1.0);
    lighting = mix(lighting, vec3(1.0), u.c[105].y);
    colour = vec4(mix(source.rgb * lighting, u.c[14].rgb, fog), source.a * u.c[105].x);
}
