#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 5) uniform sampler2D actorMask;
layout(location = 0) out vec4 result;

void main() {
    result = vec4(vec3(1.0 - texture(actorMask, uv).r), 1.0);
}
