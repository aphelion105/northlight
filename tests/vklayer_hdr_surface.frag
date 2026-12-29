#version 450
layout(location = 0) in vec4 diffuse;
layout(location = 0) out vec4 result;

void main() {
    // Both stock clamp stages lose radiance even behind a dark texture.
    result = vec4(diffuse.rgb * 0.75, diffuse.a);
}
