#version 450
#ifdef NORTHLIGHT_TEST_INDIRECT_ACTOR
#extension GL_GOOGLE_include_directive : require
#include "vklayer_actor_records.glsl"
layout(location = 11) flat out uint vDrawIndex;
#endif
#ifdef NORTHLIGHT_TEST_SHADOW_ACTOR
layout(std430, set = 3, binding = 1) readonly buffer RegisterRows { vec4 rows[]; };
#endif
// tests/vklayer_gpu.cpp: a screen rectangle (NDC x0, y0, x1, y1) at one depth, drawn as a 4-vertex strip.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;

#ifdef NORTHLIGHT_TEST_RESTART
layout(location = 0) in vec4 vertex;
layout(set = 1, binding = 0) uniform Registers { vec4 rows[18]; };
#endif

void main()
{
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
#ifdef NORTHLIGHT_TEST_RESTART
    corner = vertex.xy / vertex.z * .5 + rows[17].xx * .5;
#endif
    vec4 rectangle = quad.rect;
#ifdef NORTHLIGHT_TEST_INDIRECT_ACTOR
    vDrawIndex = uint(gl_InstanceIndex);
    if (vDrawIndex != 0u) rectangle = draws[vDrawIndex].transform[0];
#endif
    vec2 position = mix(rectangle.xy, rectangle.zw, corner);
#ifdef NORTHLIGHT_TEST_SHADOW_ACTOR
    // The test actor uses a regular perspective clip w like the stock model.
    // The push constant depth carries the distance when it is above 10 (NORTHLIGHT_TEST_ACTOR_DISTANCE), else 24 yards.
    const float distance = quad.depth > 10.0 ? quad.depth : 24.0;
    float depth = (distance - .2) * (2500.0 / 2499.8);
    if (vDrawIndex != 0u && draws[vDrawIndex].shadowBaseOffset != 0u) {
        vec4 row = rows[draws[vDrawIndex].shadowBaseOffset + 21u];
        depth = row.z * distance + row.w;
    }
    gl_Position = vec4(position * distance, depth, distance);
#else
#ifdef BOUNDARY_DEPTH
    gl_Position = vec4(position, BOUNDARY_DEPTH, 1.0);
#elif defined(NORTHLIGHT_TEST_MAGMA)
    gl_Position = vec4(position, quad.depth + .0001, 1.0);
#else
    gl_Position = vec4(position, quad.depth, 1.0);
#endif
#endif
}
