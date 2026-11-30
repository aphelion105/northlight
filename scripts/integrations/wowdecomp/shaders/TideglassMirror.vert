#version 450
layout(set = 0, binding = 4) uniform sampler2D planeImage;
layout(set = 0, binding = 11) uniform sampler2D farAttributes;
layout(set = 0, binding = 12) uniform sampler2D triangles;
layout(set = 0, binding = 15) uniform sampler2D mesh;
layout(set = 0, binding = 16, std140) uniform Params { vec4 c[256]; } u;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 lightingDepth;
layout(location = 2) out vec3 eyeRelative;
layout(location = 3) out float planeDistance;
layout(location = 4) flat out int material;
layout(location = 5) out vec3 vertexLight;

vec3 octDecode(vec2 oct)
{
    vec3 n = vec3(oct, 1.0 - abs(oct.x) - abs(oct.y));
    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(n.xy, vec2(0.0)));
    return normalize(n);
}

void main()
{
    int face = gl_VertexIndex / 3;
    vec4 indices = texelFetch(triangles, ivec2(face & 2047, face >> 11), 0);
    bool compact = u.c[99].z > 0.5;
    int i = int(indices[gl_VertexIndex % 3]) * (compact ? 1 : 2);
    ivec2 at = ivec2(i & 2047, i >> 11);
    vec4 vertex = texelFetch(mesh, at, 0);
    uint light = uint(vertex.w);
    vertexLight = vec3((uvec3(light) >> uvec3(16, 8, 0)) & 255u) * (1.0 / 255.0);
    vec4 attributes = compact ? texelFetch(farAttributes, at, 0) :
                               texelFetch(mesh, at + ivec2(1, 0), 0);
    vec2 plane = u.c[97].y > 0.5 ? vec2(u.c[97].x, 1.0) : texelFetch(planeImage, ivec2(0), 0).rg;
    vec3 normal = octDecode(compact ? attributes.zw * 2.0 - 1.0 : attributes.zw);
    bool liveTransport = u.c[103].w > 0.5;
    if (liveTransport) {
        mat3 world = mat3(u.c[101].xyz, u.c[102].xyz, u.c[103].xyz);
        vertex.xyz = world * vertex.xyz;
        normal = normalize(world * normal);
    }
    vec3 position = vertex.xyz + u.c[96].xyz;
    float mirrorZ = plane.x - u.c[7].z;
    planeDistance = (position.z - mirrorZ) * (u.c[97].z > 0.5 ? -1.0 : 1.0);
    position.z = 2.0 * mirrorZ - position.z;
    eyeRelative = position;
    vec3 view = vec3(dot(u.c[4].xyz, position), dot(u.c[5].xyz, position), dot(u.c[6].xyz, position));
    vec2 ndcTimesZ = view.xy * u.c[2].xy + view.z * u.c[2].zw;
    gl_Position = plane.y > 0.5 ? vec4(ndcTimesZ.x, -ndcTimesZ.y, view.z * u.c[3].x + u.c[3].y, view.z) :
                                  vec4(2.0, 2.0, 2.0, 1.0);
    lightingDepth = vec2(max(dot(normal, u.c[11].xyz), 0.0), view.z);
    uv = compact ? u.c[100].xy + attributes.xy * u.c[100].zw : attributes.xy;
    material = int(indices.w);
}
