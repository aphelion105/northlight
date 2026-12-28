#pragma once

namespace NorthlightCaustics {
// D3D uses row-vector world matrices, forward depth and a downward texture Y.
// Translate once on the CPU to keep the bounce calculations camera-relative.
inline void projection(float (*rows)[4], const float* matrix, const float* camera) {
    for (unsigned axis=0;axis<3;++axis) {
        const float sign=axis==1?-1.f:1.f;
        float offset=matrix[12+axis];
        for (unsigned i=0;i<3;++i) {
            rows[axis][i]=sign*matrix[i*4+axis];
            offset+=camera[i]*matrix[i*4+axis];
        }
        rows[axis][3]=sign*offset;
    }
}
}
