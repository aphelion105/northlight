#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 18) out;

layout(location = 0) in vec4 inTint[];
layout(location = 2) in vec4 inLightUv[];
layout(location = 3) in vec4 inMaskUv[];
layout(location = 10) in float inFog[];
layout(location = 11) flat in uint inDrawIndex[];

layout(location = 0) out vec4 outTint;
layout(location = 2) out vec4 outLightUv;
layout(location = 3) out vec4 outMaskUv;
layout(location = 10) out float outFog;
layout(location = 11) flat out uint outDrawIndex;

layout(std140, set = 4, binding = 1) uniform AngularCamera {
    vec4 inverseView[4];
    vec4 projection;
} angular;

void main()
{
    vec3 world[3];
    for (int i = 0; i < 3; ++i) {
        vec4 pos = gl_in[i].gl_Position;
        vec3 view = vec3(pos.x / angular.projection.x, -pos.y / angular.projection.y, pos.w * angular.projection.z);
        world[i] = view.x * angular.inverseView[0].xyz +
                   view.y * angular.inverseView[1].xyz +
                   view.z * angular.inverseView[2].xyz;
    }
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < 3; ++j) {
            vec3 d = world[j];
            vec3 p =
                face == 0 ? vec3(-d.z, d.y, d.x) :
                face == 1 ? vec3(d.z, d.y, -d.x) :
                face == 2 ? vec3(d.x, -d.z, d.y) :
                face == 3 ? vec3(d.x, d.z, -d.y) :
                face == 4 ? d :
                            vec3(-d.x, d.y, -d.z);
            gl_Layer = face;
            gl_Position = vec4(p.x, -p.y, 0.5 * p.z, p.z);
            outTint = inTint[j];
            outLightUv = inLightUv[j];
            outMaskUv = inMaskUv[j];
            outFog = inFog[j];
            outDrawIndex = inDrawIndex[j];
            EmitVertex();
        }
        EndPrimitive();
    }
}
