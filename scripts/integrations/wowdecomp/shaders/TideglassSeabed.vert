#version 450
layout(set = 0, binding = 15) uniform sampler2D triangles;
layout(set = 0, binding = 16, std140) uniform Params { vec4 tile; vec4 range; } u;
layout(location = 0) out float height;
layout(location = 1) flat out float liquid;

void main()
{
    int i = gl_VertexIndex;
    vec4 p = texelFetch(triangles, ivec2(i & 255, i >> 8), 0);
    gl_Position = vec4((p.xy - u.tile.xy) * u.tile.z - 1.0, 0.5, 1.0);
    height = p.z;
    liquid = p.w;
}
