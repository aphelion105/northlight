#version 450
layout(set = 0, binding = 0) uniform sampler2D impacts;
layout(set = 0, binding = 1) uniform sampler2D heights;
layout(set = 0, binding = 16, std140) uniform Params { vec4 tile; vec4 seabed; } u;
// The D3D9 translator maps TEXCOORD0 to location 2.
layout(location = 2) out vec4 texcoord0;

const vec2 corners[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1),
                              vec2(-1, 1), vec2(1, -1), vec2(1, 1));

void main()
{
    int impact = gl_VertexIndex / 6;
    int width = textureSize(impacts, 0).x;
    vec4 point = texelFetch(impacts, ivec2(impact % width, impact / width), 0);
    float pick = fract(sin(dot(point.xy, vec2(12.9898, 78.233))) * 43758.5453);
    bool surface = true;
    vec2 groundUV = (point.xy - u.seabed.xy) * u.seabed.z;
    if (u.seabed.w > 0.5 && all(greaterThanEqual(groundUV, vec2(0))) && all(lessThan(groundUV, vec2(1)))) {
        vec4 ground = texelFetch(heights, ivec2(groundUV * textureSize(heights, 0)), 0);
        bool land = ground.y > 0.5;
        bool water = ground.w > 0.0;
        surface = (!land && !water) || (land && abs(point.z - ground.x) < 0.75) ||
                  (water && abs(point.z - ground.z) < 0.75);
    }
    if (!surface || pick >= u.tile.w) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        texcoord0 = vec4(0.0);
        return;
    }
    vec2 offset = corners[gl_VertexIndex % 6] * (0.13 + 0.825 * point.w);
    gl_Position = vec4(((point.xy - u.tile.xy) + offset) * u.tile.z - 1.0, 0.0, 1.0);
    texcoord0 = vec4(offset, point.w, 0.0);
}
