#pragma once
#include <cstdlib>

namespace NorthlightShadowCounters {
// Explicit developer opt-in. The normal renderer allocates no statistics queries.
inline bool enabled(){
    static const bool on=[]{
        const char* value=std::getenv("NORTHLIGHT_SHADOW_STATS");
        return value&&value[0]=='1'&&!value[1];
    }();
    return on;
}
}
