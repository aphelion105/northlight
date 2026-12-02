#version 450
layout(set = 0, binding = 0) uniform sampler2D reflectionRay;
layout(location = 0) out vec4 metadata;

void main() {
    vec4 hit = texelFetch(reflectionRay, ivec2(gl_FragCoord.xy), 0);
    float source = hit.y < -2.5 ? 6.0 : hit.y < -1.5 ? 4.0 : hit.y < 0.0 ? 5.0 : 3.0;
    metadata = hit.z > 0.0 ? vec4(source, hit.z, 0.0, hit.w) : vec4(0.0);
}
