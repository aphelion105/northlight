#version 450
layout(set = 0, binding = 0) uniform sampler2D reflectionRay;
layout(set = 0, binding = 1) uniform sampler2D sceneBeforeWater;
layout(location = 0) out vec4 color;

void main() {
    vec4 hit = texelFetch(reflectionRay, ivec2(gl_FragCoord.xy), 0);
    if (hit.z <= 0.0) { color = vec4(0.0); return; }
    if (hit.y >= 0.0) { color = vec4(textureLod(sceneBeforeWater, hit.xy, 0).rgb, 1.0) * hit.w; return; }
    uint packed = uint(hit.x);
    color = vec4(vec3(packed & 255u, (packed >> 8u) & 255u, packed >> 16u) / 255.0, 1.0) * hit.w;
}
