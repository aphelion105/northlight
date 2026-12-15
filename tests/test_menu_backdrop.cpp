#include "menu_backdrop.h"
#include <cassert>
#include <cmath>

using namespace NorthlightMenuBackdrop;

// Valid rows: direct (.5,.6,.7), ambient (1,2,3), direction (0,0,1) packed through the w lanes.
static void valid(float (&n)[31][4]) {
    for (auto &row : n) for (float &v : row) v=0;
    n[10][0]=.5f;n[10][1]=.6f;n[10][2]=.7f;n[10][3]=1;
    n[11][0]=1;n[11][1]=2;n[11][2]=3;n[11][3]=.6f;
    n[12][0]=.6f;n[12][1]=.64f;n[12][2]=.48f;n[12][3]=0;
}
static bool near(float a,float b) { return std::abs(a-b)<1e-5f; }

int main() {
    float n[31][4];
    Light l{};

    valid(n);
    assert(lighting(n,l));
    // Local direction is (-x, z, -y)/|dir|; |(.6,.64,.48)|==1.
    assert(near(l.direction[0],-.6f) && near(l.direction[1],.48f) && near(l.direction[2],-.64f));
    assert(near(l.direct[0],.5f) && near(l.direct[2],.7f) && near(l.ambient[1],2) && near(l.ambient[2],3));

    // Normalises a slightly long direction.
    valid(n);
    n[12][0]=.6f*1.01f;n[12][1]=.64f*1.01f;n[12][2]=.48f*1.01f;n[11][3]=n[12][0];
    assert(lighting(n,l) && near(l.direction[0],-.6f) && near(l.direction[1],.48f));

    // Mismatched rows.
    valid(n);n[10][3]=1.01f;
    Light keep{};keep.direct[0]=9;
    assert(!lighting(n,keep) && keep.direct[0]==9);  // reject leaves output untouched
    valid(n);n[11][3]=.7f;assert(!lighting(n,l));

    // Direction length outside (.98,1.02).
    valid(n);n[12][0]=n[11][3]=.5f;assert(!lighting(n,l));
    valid(n);n[12][0]=n[11][3]=.7f;assert(!lighting(n,l));

    // Direct outside [0,1], ambient outside [0,4].
    valid(n);n[10][1]=1.01f;assert(!lighting(n,l));
    valid(n);n[10][0]=-.01f;assert(!lighting(n,l));
    valid(n);n[11][2]=4.01f;assert(!lighting(n,l));
    valid(n);n[11][1]=-.01f;assert(!lighting(n,l));

    const float expected[16]={1,0,0,0,0,0,1,0,0,-1,0,0,0,0,0,1};
    for (unsigned i=0;i<16;++i) assert(viewRows()[i]==expected[i]);
    return 0;
}
