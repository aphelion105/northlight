#version 450
layout(location = 0) in vec2 uv;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#ifdef INSPECT_NORMALS
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 2) uniform usampler2D receiverStencil;
layout(set = 0, binding = 14) uniform sampler2D normals;

#include "MaterialNormals.glsl"

void main() {
    float d = (textureLod(depth, uv, 0.0).r - regs.c[1].w) * regs.c[2].x;
    if (d >= 0.99999) {
        colour = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    uint receiver = originalReceiver(texelFetch(receiverStencil, ivec2(gl_FragCoord.xy), 0).r);
    vec3 n = materialSurfaceNormal(uv, receiver, textureLod(normals, uv, 0.0).xyz);
    colour = vec4(clamp(n * 0.5 + 0.5, 0.0, 1.0), 1.0);
}
#else
layout(set = 0, binding = 0) uniform sampler2D inspected;

void main() {
    vec3 rgb;
    if (regs.c[0].x >= 2.0) {
        rgb = vec3(regs.c[0].x - 2.0);
    } else {
        rgb = max(textureLod(inspected, uv, 0.0).rgb, vec3(0.0));
        if (regs.c[0].x > 0.5)
            rgb = mix(rgb * 12.92, 1.055 * pow(rgb, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), rgb));
    }
    colour = vec4(rgb, 1.0);
}
#endif
