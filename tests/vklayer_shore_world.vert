#version 450
// tests/vklayer_gpu.cpp: perspective 3D world quad for the Vulkan shoreline beach fixture.
// Keep color at offset 16 so it shares quad.frag.spv, liquid.frag.spv, and actor.frag.spv.
layout(push_constant) uniform WorldQuad {
    vec4 origin;
    vec4 color;
    vec4 axisU;
    vec4 axisV;
    vec4 camPos;
} q;

void main()
{
    vec2 uv = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec3 w = q.origin.xyz + q.axisU.xyz * uv.x + q.axisV.xyz * uv.y;
    vec3 rel = w - q.camPos.xyz;
    const float nearZ = 0.2;
    const float farZ = 2500.0;
    float d = max(rel.x, nearZ);
    float clipX = rel.y * 1.1;
    float clipY = -rel.z * 1.96;
    float clipZ = (d - nearZ) * (farZ / (farZ - nearZ));
    gl_Position = vec4(clipX, clipY, clipZ, d);
}
