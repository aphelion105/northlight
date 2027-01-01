#pragma once
#include <chrono>
#include <cstddef>

namespace NorthlightShaderWarmup {
// The budget limits when we start another creation. One driver call may
// take longer than the whole slice. A transient failure leaves the same
// job at the front for the next Present.
template<class Clock=std::chrono::steady_clock,class Create>
inline void advance(unsigned& completed,std::size_t count,Create&& create){
    if(completed>=count)return;
    const auto deadline=Clock::now()+std::chrono::milliseconds(3);
    do{
        if(!create(completed))return;
        ++completed;
    }while(completed<count&&Clock::now()<deadline);
}
} // namespace NorthlightShaderWarmup
