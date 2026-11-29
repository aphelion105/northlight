#version 450
layout(set = 0, binding = 16, std140) uniform Params { vec4 tile; vec4 range; } u;
layout(location = 0) in float height;
layout(location = 1) flat in float liquid;
layout(location = 0) out vec4 result;

void main()
{
    if (height < u.range.x || height > u.range.y) discard;
    // MAX combines independently the highest terrain facet and highest liquid facet.
    result = liquid > 0.5 ? vec4(-1e6, 0.0, height, 1.0) : vec4(height, 1.0, -1e6, 0.0);
}
