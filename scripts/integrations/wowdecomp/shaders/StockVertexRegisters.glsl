layout(location = 11) flat out uint vDrawIndex;
struct PerDrawData {
    mat4 transform;
    vec4 params;
    vec4 tex[3];
    uvec4 texIndices;
    uint flags;
    uint boneBase;
    uint shadowBase;
    uint highBase;
};
layout(std430, set = 3, binding = 0) readonly buffer DrawRecords { PerDrawData draws[]; };
layout(std430, set = 3, binding = 1) readonly buffer RegisterRows { vec4 rows[]; };

vec4 ReadVertexReg(int row) {
    if (row < 0 || row >= 256) return vec4(0.0);
    if (gl_InstanceIndex != 0) {
        uint i = uint(gl_InstanceIndex);
#ifdef STOCK_HIGH_REGISTERS
        if (row >= 224)
            return draws[i].highBase != 0u ? rows[draws[i].highBase + uint(row - 224)] : regs.v[row];
#endif
        if (row >= 31 && draws[i].boneBase != 0u)
            return rows[draws[i].boneBase + uint(row - 31)];
        if (draws[i].shadowBase != 0u)
            return rows[draws[i].shadowBase + 17u + uint(row)];
    }
    return regs.v[row];
}
