#version 450
layout(set = 0, binding = 13) uniform sampler2D coverage;
layout(location = 0) in vec2 cutoutUV;
layout(location = 1) flat in vec4 cutoutRect;
layout(location = 2) flat in float cutoutThreshold;
layout(location = 0) out float depth;

void main() {
    if (cutoutThreshold > 0.0) {
        vec2 atlasUV = cutoutRect.xy + fract(cutoutUV) * cutoutRect.zw;
        if (texture(coverage, atlasUV).r < cutoutThreshold) discard;
    }
    // Reversed depth with MAX blending keeps the caster closest to the sun.
    depth = gl_FragCoord.z;
}
