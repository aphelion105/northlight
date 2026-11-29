#version 450
layout(set = 0, binding = 4) uniform sampler2D planeImage;
layout(set = 0, binding = 15) uniform sampler2D mesh;
layout(set = 0, binding = 16, std140) uniform Params { vec4 c[256]; } u;
layout(location = 0) out vec2 uv;
layout(location = 1) out float planeDistance;
layout(location = 2) out float viewDepth;
layout(location = 3) out float diffuse;

void main()
{
    int corner = gl_VertexIndex * 4;
    ivec2 at = ivec2(corner & 2047, corner >> 11);
    vec4 vertex = texelFetch(mesh, at, 0);
    vec4 attributes = texelFetch(mesh, at + ivec2(1, 0), 0);
    vec4 weights = texelFetch(mesh, at + ivec2(2, 0), 0);
    ivec4 bones = ivec4(texelFetch(mesh, at + ivec2(3, 0), 0));
    vec3 eye = vec3(0.0);
    vec3 normal = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        if (weights[i] <= 0.0) continue;
        int row = 108 + bones[i] * 3;
        eye += weights[i] * vec3(dot(u.c[row], vec4(vertex.xyz, 1.0)),
                                  dot(u.c[row + 1], vec4(vertex.xyz, 1.0)),
                                  dot(u.c[row + 2], vec4(vertex.xyz, 1.0)));
        normal += weights[i] * vec3(dot(u.c[row].xyz, attributes.xyz),
                                     dot(u.c[row + 1].xyz, attributes.xyz),
                                     dot(u.c[row + 2].xyz, attributes.xyz));
    }
    vec4 p = vec4(eye, 1.0);
    vec3 position = vec3(dot(u.c[100], p), dot(u.c[101], p), dot(u.c[102], p));
    vec3 direction = vec3(dot(u.c[100].xyz, normal), dot(u.c[101].xyz, normal), dot(u.c[102].xyz, normal));
    vec2 plane = u.c[97].y > 0.5 ? vec2(u.c[97].x, 1.0) : texelFetch(planeImage, ivec2(0), 0).rg;
    float mirrorZ = plane.x - u.c[7].z;
    planeDistance = (position.z - mirrorZ) * (u.c[97].z > 0.5 ? -1.0 : 1.0);
    position.z = 2.0 * mirrorZ - position.z;
    vec3 view = vec3(dot(u.c[4].xyz, position), dot(u.c[5].xyz, position), dot(u.c[6].xyz, position));
    vec2 ndcTimesZ = view.xy * u.c[2].xy + view.z * u.c[2].zw;
    gl_Position = plane.y > 0.5 ? vec4(ndcTimesZ.x, -ndcTimesZ.y, view.z * u.c[3].x + u.c[3].y, view.z) :
                                  vec4(2.0, 2.0, 2.0, 1.0);
    vec4 coords = vec4(attributes.w, vertex.w, 0.0, 1.0);
    uv = vec2(dot(u.c[103], coords), dot(u.c[104], coords));
    viewDepth = view.z;
    diffuse = max(dot(direction, u.c[11].xyz) * inversesqrt(max(dot(direction, direction), 1e-8)), 0.0);
}
