#version 450
layout(set = 0, binding = 16, std140) uniform Params { vec4 tile; vec4 range; } u;
layout(set = 0, binding = 0) uniform sampler2D measured;
layout(location = 0) in float height;
layout(location = 1) flat in float liquid;
layout(location = 0) out vec4 result;

void main()
{
    if (height < u.range.x || height > u.range.y) discard;
    if (liquid == 2.0) {
        // Match the topmost liquid, so water underneath magma cannot light a bridge.
        vec4 cell = texelFetch(measured, ivec2(gl_FragCoord.xy), 0);
        if (cell.w < 0.5 || abs(cell.z - height) > 0.01) discard;
        result = vec4(cell.xyz, 1.0);
        return;
    }
    // MAX also retains the lowest liquid height, encoded relative to this build's
    // upper Z bound. Any WMO liquid marks the cell as unsuitable for a beach.
    float inverted = liquid > 2.5 ? 1e6 : 1.0 + u.range.y - height;
    result = liquid > 0.5 ? vec4(-1e6, 0.0, height, inverted) : vec4(height, 1.0, -1e6, 0.0);
}
