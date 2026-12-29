#pragma once

// Both kernels use the same c2 row on every backend. An empty layout selects
// compact sampling at presentation, including recovery after a failed pass.
namespace NorthlightBloom {
struct Layout {
    unsigned width=0,height=0;

    static constexpr Layout compact(unsigned w,unsigned h){
        return {w>1?w/2:1,h>1?h/2:1};
    }
    // The compact kernel has an unused alpha channel. Carry a low-pass
    // luminance estimate there without fetching any more scene texels.
    void horizontal(float (&row)[4],unsigned w,bool gradient=false) const {
        row[0]=2.f/w;row[1]=row[2]=0;row[3]=gradient?1.f:0.f;
    }
    void vertical(float (&row)[4],bool gradient=false) const {
        row[0]=0;row[1]=1.f/height;row[2]=1;row[3]=gradient?1.f:0.f;
    }
    static constexpr Layout reduced(unsigned w,unsigned h){
        return {(w+15)/16,(h+15)/16};
    }
    void reduction(float (&row)[4],unsigned w,unsigned h) const {
        row[0]=1.f/w;row[1]=1.f/h;
        row[2]=float(w)/width;row[3]=float(h)/height;
    }
    void resolve(float (&row)[4]) const {
        row[0]=1.f/width;row[1]=1.f/height;
        row[2]=row[3]=0;
    }
    void presentation(float (&row)[4]) const {
        row[2]=float(width);row[3]=float(height);
    }
};
inline bool useWide(float strength,float enabled){return strength>0 && enabled>=.5f;}
}
