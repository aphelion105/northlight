#version 450
layout(location = 0) out vec4 vertexColour;
layout(location = 2) out vec4 texcoord0;
layout(location = 3) out vec4 texcoord1;
layout(location = 4) out vec4 texcoord2;
layout(location = 5) out vec4 texcoord3;
layout(location = 6) out vec4 texcoord4;
layout(location = 7) out vec4 texcoord5;
layout(location = 10) out float fog0;
layout(location = 11) flat out uint vDrawIndex;
void main() {
    vec2 uv = vec2(gl_VertexIndex & 1, (gl_VertexIndex >> 1) & 1);
    gl_Position = vec4((uv * 2.0 - 1.0) * 4.0, 2.0, 4.0);
    vertexColour = vec4(0.65, 0.65, 0.65, 0.8);
    texcoord0 = vec4(uv, 0.0, 0.0);
    // Both near branches and each of the three distant branches get pixels.
    texcoord1 = vec4(uv.x, 0.0, uv.y * 20.0, 0.0);
    texcoord2 = vec4(0.7, 0.0, 0.0, 0.0);
    texcoord3 = vec4(uv.x * 2.0 - 0.8, 0.12, 0.45, -0.6);
    texcoord4 = vec4(uv.x * 3.0 - 0.5, 0.25, 0.5, 0.15);
    texcoord5 = vec4(uv.x * 3.0 - 1.6, -0.5, 0.55, 0.55);
    fog0 = 0.8;
    vDrawIndex = uint(gl_InstanceIndex);
}
