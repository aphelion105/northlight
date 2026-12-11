#include "../src/vklayer/static_sun_rejection.h"
#include <cassert>
int main(){
    NorthlightStaticSun::Rejection memo;
    // Nothing rejected yet: every build is allowed.
    assert(!memo.blocks("Northrend",64,128,192,512));
    memo.reject("Northrend",64,128,192,512);
    // The same snapped location and crop are not rebuilt: an over-budget arena cannot change.
    assert(memo.blocks("Northrend",64,128,192,512));
    // A different cell, crop, or map is a different build and is allowed.
    assert(!memo.blocks("Northrend",128,128,192,512));
    assert(!memo.blocks("Northrend",64,128,192,576));
    assert(!memo.blocks("Azeroth",64,128,192,512));
    // A later rejection replaces the earlier one.
    memo.reject("Northrend",128,128,192,512);
    assert(memo.blocks("Northrend",128,128,192,512)&&!memo.blocks("Northrend",64,128,192,512));
    memo.clear();
    assert(!memo.blocks("Northrend",128,128,192,512));
    return 0;
}
