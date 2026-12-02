struct PerDrawData {
    mat4 transform;
    vec4 params;
    vec4 tex[3];
    uvec4 texIndices;
    uint flags;
    uint boneBaseOffset;
    uint shadowBaseOffset;
    uint shadowHighBaseOffset;
};
layout(std430, set = 3, binding = 0) readonly buffer DrawRecords { PerDrawData draws[]; };
