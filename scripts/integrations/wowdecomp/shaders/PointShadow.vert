#version 450
layout(set = 0, binding = 14) uniform sampler2D indices;
layout(set = 0, binding = 15) uniform sampler2D casters;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#include "PointShadowFaces.glsl"
layout(location = 2) out vec3 fromEmitter;

#ifdef POINT_TRANSMISSION
layout(location = 0) out vec2 maskUv;
layout(location = 1) flat out ivec3 maskLayout;
#endif

void main() {
    int index = gl_VertexIndex;
#ifdef POINT_TRANSMISSION
    int width = textureSize(casters, 0).x;
    int texel = 2 * index;
    vec4 positionU = texelFetch(casters, ivec2(texel % width, texel / width), 0);
    vec4 vLayout = texelFetch(casters, ivec2((texel + 1) % width, (texel + 1) / width), 0);
    vec3 world = positionU.xyz;
    maskUv = vec2(positionU.w, vLayout.x);
    maskLayout = ivec3(vLayout.yzw);
#else
    if (regs.c[1].y > 0.5) {
        int indexWidth = textureSize(indices, 0).x;
        index = int(texelFetch(indices, ivec2(index % indexWidth, index / indexWidth), 0).r);
    }
    int width = textureSize(casters, 0).x;
    vec3 world = texelFetch(casters, ivec2(index % width, index / width), 0).xyz;
#endif
    fromEmitter = world - regs.c[0].xyz;
    vec3 p = pointFace(fromEmitter, int(regs.c[1].x));
    gl_Position = vec4(p.xy, pointClipDepth(p.z, regs.c[0].w), p.z);
}
