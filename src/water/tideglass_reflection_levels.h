#pragma once

#include <array>
#include <cmath>

namespace NorthlightTideglassX64 {
class ReflectionLevels {
public:
    static constexpr unsigned limit=4;
    static constexpr float mergeDistance=0.15f;

    void add(float height,float priority) {
        if(!std::isfinite(height)||!std::isfinite(priority))return;
        for(unsigned i=0;i<count;++i){
            if(std::fabs(heights[i]-height)>mergeDistance)continue;
            if(priorities[i]<=priority)return;
            for(unsigned j=i+1;j<count;++j){
                heights[j-1]=heights[j];
                priorities[j-1]=priorities[j];
            }
            --count;
            break;
        }

        unsigned at=0;
        while(at<count&&(priorities[at]<priority||(priorities[at]==priority&&heights[at]<height)))++at;
        if(at==limit)return;
        if(count<limit)++count;
        for(unsigned i=count-1;i>at;--i){
            heights[i]=heights[i-1];
            priorities[i]=priorities[i-1];
        }
        heights[at]=height;
        priorities[at]=priority;
    }

    std::array<float,limit> heights{};
    unsigned count=0;

private:
    std::array<float,limit> priorities{};
};
}
