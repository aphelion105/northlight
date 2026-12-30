#include "wmo_subdivision.hlsli"

// Only the edge endpoints set this factor. Adjacent patches get the same
// tessellation even when their third vertices or material constants differ.
float nlEdgeLevel(vec4 a, vec4 b) {
    if (nl.geometry.x <= 0.0 || nl.geometry.y <= 0.0 || nl.viewport.z <= 0.0 || nl.viewport.w <= 0.0) return 1.0;
#ifdef NORTHLIGHT_WALL
    float nearZ = max(0.0, min(a.w, b.w));
    if (nearZ >= nl.geometry.y || max(a.w, b.w) <= 0.01) return 1.0;
    vec2 delta = (a.xy / max(a.w, 0.1) - b.xy / max(b.w, 0.1)) * (0.5 / nl.viewport.zw);
    return nlWallLevel(length(delta), nearZ, nl.geometry.y, nl.geometry.z);
#else
    if (min(a.w, b.w) <= 0.01) return 1.0;
    float nearZ = min(a.w, b.w);
    float rangeFade = 1.0 - smoothstep(nl.geometry.y * 0.65, nl.geometry.y, nearZ);
    vec2 delta = (a.xy / a.w - b.xy / b.w) * (0.5 / nl.viewport.zw);
    float detail = clamp(nl.geometry.z, 1.0, 5.0);
    float requested = clamp(length(delta) / (30.0 - 4.0 * detail), 1.0, 1.0 + 2.0 * detail);
    return mix(1.0, requested, rangeFade);
#endif
}

void main() {
    gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;
    NL_COPY_OUTPUTS
    if (gl_InvocationID == 0) {
        gl_TessLevelOuter[0] = nlEdgeLevel(gl_in[1].gl_Position, gl_in[2].gl_Position);
        gl_TessLevelOuter[1] = nlEdgeLevel(gl_in[2].gl_Position, gl_in[0].gl_Position);
        gl_TessLevelOuter[2] = nlEdgeLevel(gl_in[0].gl_Position, gl_in[1].gl_Position);
        gl_TessLevelInner[0] = max(gl_TessLevelOuter[0], max(gl_TessLevelOuter[1], gl_TessLevelOuter[2]));
    }
}
