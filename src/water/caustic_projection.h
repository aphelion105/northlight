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
// Both D3D fine maps are rasterized on a 1024-square grid with the
// sample centre half a texel past the projected clip coordinate.
inline void actorProjection(float (*rows)[4], const float* matrix, const float* camera) {
    projection(rows,matrix,camera);
    rows[0][3]+=1.f/1024;
    rows[1][3]+=1.f/1024;
}
}
