#version 450
layout(set = 0, binding = 16, std140) uniform Params { vec4 tile; vec4 range; } u;
layout(set = 0, binding = 0) uniform sampler2D measured;
layout(location = 0) in float height;
layout(location = 1) flat in float liquid;
layout(location = 0) out vec4 result;

void main()
{
    if (height < u.range.x || height > u.range.y) discard;
    if (liquid > 1.5) {
        // Match the topmost liquid, so water underneath magma cannot light a bridge.
        vec4 cell = texelFetch(measured, ivec2(gl_FragCoord.xy), 0);
        if (cell.w < 0.5 || abs(cell.z - height) > 0.01) discard;
        result = cell;
        return;
    }
    // MAX combines independently the highest terrain facet and highest liquid facet.
    result = liquid > 0.5 ? vec4(-1e6, 0.0, height, 1.0) : vec4(height, 1.0, -1e6, 0.0);
}
